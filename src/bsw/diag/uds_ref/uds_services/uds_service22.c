/**
 * @file uds_service22.c
 * @brief T16a 参考 UDS 移植：多 DID 整条预检 + 组包。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 *
 * @section svc22_layout 为什么拆成 check / action
 *
 *          原实现把"四项门限判定"和"按序组包"写在同一个函数体里，靠一句注释
 *          `预检通过之前禁止写入任何部分结果` 约束行为。这种"靠注释维持的不变量"
 *          正是变异用例 `partial_did` 要抓的东西：把注释违反掉，代码照样编译、
 *          照样跑，只有那条变异测试会红。
 *
 *          拆开之后约束变成**结构性的**：@ref svc22_check 只读 `msg` 与 `obj` 的
 *          会话/安全状态，返回一个 NRC；@ref svc22_action 只在 `nrc == 0` 时被调用，
 *          不必再问"现在能不能写 payload"。写不写、什么时候写，由调用顺序而不是
 *          注释来保证。
 *
 * @section svc22_priority 门限优先级
 *
 *          规则表 @ref s_did_rules 的**下标顺序即优先级**：整条请求里任一 DID 撞上
 *          多条规则时，取下标最小的那条的 NRC。当前顺序
 *          会话(0x31) → 安全(0x33) → 存在性/可读(0x31)，容量(0x14) 最后单独判。
 *
 *          **不是"按请求里 DID 的先后顺序遇错即返"**：那样 `22 1234 F202`
 *          （未知 DID + 未解锁 DID）会先撞 0x31，而合同要求 0x33
 *          （安全优先于范围，见 `test_uds_ref.py` 的 `priority` 黄金向量）。
 *          实现上用失败位图先把整条请求扫完，再按规则顺序挑，两者才等价。
 *
 * @author binbina
 * @version V1.1.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 * | V1.1.0 | 2026-11-02 | binbina | 判定分层：NRC 常量化、门限改规则表、check/action 分离、消 F186 魔数 |
 */
#include "../uds_user.h"
#include <string.h>

/** @brief 规则槽位；**顺序即优先级**，改顺序等于改合同 */
enum {
    SVC22_RULE_SESSION = 0, /**< 当前会话是否落在 session_mask 内 */
    SVC22_RULE_SECURITY,    /**< 已解锁等级是否达到 security */
    SVC22_RULE_RANGE,       /**< 可读性与数据源齐备（未知 DID 也归这一档） */
    SVC22_RULE_COUNT
};

/** @brief 一条 DID 级门限规则 */
typedef struct {
    /** @brief 返回 true 表示该 DID 满足本规则 */
    bool (*pass)(const UdsType *obj, const Uds_DidType *did);
    uint8_t nrc; /**< 不满足时的 NRC，取自 @ref uds_ref_nrc */
} Uds_DidRuleType;

/* 移植自 ref/middleware_cva/uds/user/uds_service22.c 的 DID 查找要点。
 * 修改点：不可变表；session 为许可掩码；安全为最低等级。
 */
static const Uds_DidType *uds_find_did(const UdsType *obj, const uint8_t *msg)
{
    uint16_t i;
    uint16_t did = (uint16_t)(((uint16_t)msg[0] << 8U) | msg[1]);
    for (i = 0U; i < obj->did_num; i++) {
        if (obj->did_table[i].did == did) {
            return &obj->did_table[i];
        }
    }
    return NULL;
}

/** @brief 会话门限：DID 声明的许可掩码必须含当前会话位 */
static bool did_rule_session(const UdsType *obj, const Uds_DidType *did)
{
    return (did->session_mask & (uint8_t)(1U << obj->session)) != 0U;
}

/** @brief 安全门限：当前解锁等级不低于 DID 要求 */
static bool did_rule_security(const UdsType *obj, const Uds_DidType *did)
{
    return obj->securityLevel >= did->security;
}

/** @brief 存在性/可读性：不可读、或常量源没有指针，都按"范围不成立"处理
 *  @note 常量源缺指针是配置错误（cfgcheck R42 会拒），此处仍判一次 ——
 *        运行期不能把 `memcpy(NULL, ...)` 的命运交给另一个工具的检查结果。
 */
static bool did_rule_range(const UdsType *obj, const Uds_DidType *did)
{
    (void)obj;
    if (!did->readable) {
        return false;
    }
    return (did->src == UDS_DID_SRC_SESSION) || (did->bytes != NULL);
}

/** @brief 门限表：**顺序必须与 @ref SVC22_RULE_* 一致**，顺序即优先级
 *  @note 刻意不写显式数组大小：由 sizeof 推导后，漏配或多配一条都会让下面的
 *        编译期断言失败。写死 `[SVC22_RULE_COUNT]` 会让 sizeof 恒等于容量，
 *        断言变成恒真（cfg 风格门禁 R2 专门禁这种写法）。
 */
static const Uds_DidRuleType s_did_rules[] = {
    { did_rule_session,  UDS_NRC_REQUEST_OUT_OF_RANGE },
    { did_rule_security, UDS_NRC_SECURITY_ACCESS_DENIED },
    { did_rule_range,    UDS_NRC_REQUEST_OUT_OF_RANGE }
};

_Static_assert(sizeof(s_did_rules) / sizeof(s_did_rules[0]) == (size_t)SVC22_RULE_COUNT,
               "rule table must list every slot exactly once");

/**
 * @brief 单条 DID 命中了哪些规则（按位索引 @ref SVC22_RULE_*）
 *
 * @param[in] obj 已提交会话与安全等级的实例
 * @param[in] did 已查表命中的 DID 条目，非 NULL
 *
 * @return 失败位图；0 表示全部通过
 *
 * @note 不短路：同一条 DID 可能同时违反会话与安全门限，两条都要记进位图，
 *       否则"多门限 DID 到底该回哪个 NRC"就取决于遍历顺序了。
 */
static uint8_t svc22_rule_fail_mask(const UdsType *obj, const Uds_DidType *did)
{
    uint8_t failed = 0U;
    uint8_t i;

    for (i = 0U; i < (uint8_t)SVC22_RULE_COUNT; i++) {
        if (!s_did_rules[i].pass(obj, did)) {
            failed |= (uint8_t)(1U << i);
        }
    }
    return failed;
}

/**
 * @brief 整条请求预检：只读，**不改** obj->payload
 *
 * @param[in] obj 已提交会话与安全等级的实例
 * @param[in] msg 请求快照，msg[0]=0x22，其后每 2 字节一个 DID
 * @param[in] len 请求长度
 *
 * @return 0 表示整条可读；否则为应回给 tester 的 NRC
 * @retval UDS_NRC_INCORRECT_LENGTH 长度为偶数（22 服务形如 1 + 2n）
 * @retval UDS_NRC_REQUEST_OUT_OF_RANGE 未知 DID / 不可读 / 无数据源 / 会话不满足
 * @retval UDS_NRC_SECURITY_ACCESS_DENIED 未解锁
 * @retval UDS_NRC_RESPONSE_TOO_LONG 组包后超出载荷上限
 *
 * @note 必须扫完整条请求再定 NRC。遇错即返会改变优先级语义，见文件头
 *       @ref svc22_priority。
 */
static uint8_t svc22_check(const UdsType *obj, const uint8_t *msg, uint16_t len)
{
    uint16_t pos;
    uint16_t total = 1U;
    uint8_t failed = 0U;
    uint8_t i;
    bool capacity_ok = true;

    if ((len & 1U) == 0U) {
        return (uint8_t)UDS_NRC_INCORRECT_LENGTH;
    }
    for (pos = 1U; pos < len; pos = (uint16_t)(pos + 2U)) {
        const Uds_DidType *did = uds_find_did(obj, &msg[pos]);
        if (did == NULL) {
            /* 未知 DID 与"不可读"同属范围失败，共用一个槽位。 */
            failed |= (uint8_t)(1U << SVC22_RULE_RANGE);
            continue;
        }
        failed |= svc22_rule_fail_mask(obj, did);
        /* 容量依赖已累计长度，不是单条 DID 的属性，故不进规则表。
         * 两个条件都用减法形式：total 逼近上限时加法会回绕并绕过检查。 */
        if ((total > (UDS_MAX_PAYLOAD_SIZE - 2U)) ||
            (did->length > (UDS_MAX_PAYLOAD_SIZE - total - 2U))) {
            capacity_ok = false;
        } else {
            total = (uint16_t)(total + 2U + did->length);
        }
    }
    for (i = 0U; i < (uint8_t)SVC22_RULE_COUNT; i++) {
        if ((failed & (uint8_t)(1U << i)) != 0U) {
            return s_did_rules[i].nrc;
        }
    }
    return capacity_ok ? 0U : (uint8_t)UDS_NRC_RESPONSE_TOO_LONG;
}

/**
 * @brief 组包并发出正响应；前置条件由 @ref svc22_check 保证
 *
 * @param[in,out] obj 实例，`payload` 在此被覆写为 0x62 响应
 * @param[in]     msg 请求快照（与 obj->payload 是不同缓冲区，可安全覆写 payload）
 * @param[in]     len 请求长度
 *
 * @note 重复 DID 按请求顺序重复输出，不做合并。
 */
static void svc22_action(UdsType *obj, const uint8_t *msg, uint16_t len)
{
    uint16_t pos;
    uint16_t out = 1U;

    /* 0x62 = 0x22 | 0x40：ISO 14229-1 规定正响应 SID 为请求 SID 置 bit6。 */
    obj->payload[0] = 0x62U;
    for (pos = 1U; pos < len; pos = (uint16_t)(pos + 2U)) {
        const Uds_DidType *did = uds_find_did(obj, &msg[pos]);
        if (did == NULL) {
            /* 预检已拒绝未知 DID，正常不可达。但万一配置表在两次扫描之间被改，
             * 也必须给出响应：静默返回会让 tester 一直等 P2，比回一个错误码难查。 */
            (void)Uds_NegativeResponse(obj, 0x22U, UDS_NRC_REQUEST_OUT_OF_RANGE);
            return;
        }
        obj->payload[out] = msg[pos];
        obj->payload[out + 1U] = msg[pos + 1U];
        out = (uint16_t)(out + 2U);
        if (did->src == UDS_DID_SRC_SESSION) {
            obj->payload[out] = obj->session;
        } else {
            (void)memcpy(&obj->payload[out], did->bytes, did->length);
        }
        out = (uint16_t)(out + did->length);
    }
    (void)Uds_PositiveResponse(obj, obj->payload, out);
}

/** @brief 0x22 ReadDataByIdentifier 入口：先整条预检，通过后再组包
 *  @param[in,out] obj 实例
 *  @param[in]     msg 请求快照
 *  @param[in]     len 请求长度（调用方已保证不小于 min_len）
 */
Uds_ResultType UdsService22_ReadDataByIdentifier(UdsType *obj, const uint8_t *msg, uint16_t len,
                                                 Uds_OpStatusType op)
{
    uint8_t nrc = svc22_check(obj, msg, len);

    if (nrc != 0U) {
        (void)Uds_NegativeResponse(obj, 0x22U, nrc);
        return UDS_RES_DONE;
    }
    svc22_action(obj, msg, len);
    (void)op;
    return UDS_RES_DONE;
}
