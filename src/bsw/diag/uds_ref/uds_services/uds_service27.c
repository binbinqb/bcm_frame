/**
 * @file uds_service27.c
 * @brief T16a 参考 UDS 移植：level1 台架门与实例限次。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.2.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.1.0 | 2026-11-01 | binbina | 台架直通扩展为**所有子功能放行**（含未知子功能、未取 seed 直接给 key、
 * |      |      |      | 长度不符）；会话门限保留；关闭 `CONFIG_UDS_SEC_BENCH_PASS` 后回到严格路径 |
 * | V1.2.0 | 2026-11-03 | binbina | 直通**按子功能给对等级**：01/02→Level 1、03/04→Level 3（原来一律给 1，
 * |      |      |      | 会让 Boot 编程会话永远解不开）；补量产前必须完成的四项 TODO |
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#include "../uds_user.h"

#if defined(CONFIG_UDS_SEC_BENCH_PASS) && (CONFIG_UDS_SEC_BENCH_PASS != 0)
#pragma message("UDS REF 27 BENCH PASS: NOT FOR PRODUCTION")
#endif

/* 移植自 ref/middleware_cva/uds/user/uds_service27.c 的种子生成要点。
 * 修改点：移除随机库；非零状态按实例保存，仅用于台架，不构成安全算法。
 */
static void uds_generate_seed(UdsType *obj, uint8_t *seed)
{
    uint8_t i;
    obj->seed_state = (obj->seed_state >> 1U) ^
        ((obj->seed_state & 1U) != 0U ? 0x80200003UL : 0U);
    for (i = 0U; i < 4U; i++) {
        seed[i] = (uint8_t)(obj->seed_state >> (24U - (8U * i)));
    }
}

/* 严格路径的密钥校验（仅在关闭直通时可达）。
 * **没有真实算法**：一律失败，不伪造产品算法，也不在这里计数——
 * 台架直通的放行不经过本函数，计数在 `uds_bench_pass` 分支里累加。 */
static bool uds_validate_key(UdsType *obj)
{
    (void)obj;
    return false;
}

/* 台架直通开关（编译期）。开启时**任何**子功能都放行，含未知子功能、
 * 未取 seed 直接给 key、长度不符——目的是让台架脚本不必逐条适配。
 * 这是台架口径，**不是** ISO 语义；关闭后必须回到下面的严格路径。 */
static bool uds_bench_pass(void)
{
#if defined(CONFIG_UDS_SEC_BENCH_PASS) && (CONFIG_UDS_SEC_BENCH_PASS != 0)
    return true;
#else
    return false;
#endif
}

/* 移植自 ref/middleware_cva/uds/user/uds_service27.c；保留 seed/key 顺序和限次延时。
 * 修改点：只支持 level1；失败计数和延时按实例保存，切会话不清零；
 *         新增"台架直通下所有子功能放行"（2026-11-01 用户裁定）。
 */
Uds_ResultType UdsService27_SecurityAccess(UdsType *obj, const uint8_t *msg, uint16_t len,
                                           Uds_OpStatusType op)
{
    uint8_t sub = msg[1] & 0x7FU;
    uint8_t response[6] = {0x67U, sub, 0U, 0U, 0U, 0U};
    uint32_t now = obj->tp.now_ms(obj->tp.user);
    if (obj->delay_valid) {
        if ((uint32_t)(now - obj->delay_started_ms) < UDS_REF_SEC_DELAY_MS) {
            (void)Uds_NegativeResponse(obj, 0x27U, 0x37U);
            return UDS_RES_DONE;
        }
        obj->delay_valid = false;
        obj->failed_keys = 0U;
    }
    /* 会话门限对两条路径都生效：默认会话下 `27` 一律 0x7E（ISO 语义，
     * 台架也不该看到"默认会话就能解锁"的假象）。 */
    if (obj->session == UDS_SESSION_DEFAULT) {
        (void)Uds_NegativeResponse(obj, 0x27U, 0x7EU);
        return UDS_RES_DONE;
    }
    if (uds_bench_pass()) {
        /* ★★ 台架直通（2026-11-03 用户裁定：27 暂时不管等级，全部直接通过）。
         *
         * 放行规则按 ISO 的"奇请求种子 / 偶发送密钥"来，**但等级是算出来的**，
         * 不是一律给 1：
         *   01/02 → Level 1（应用扩展会话用，如 2E 写 VIN）
         *   03/04 → Level 3（Boot 编程会话用，0x34/0x36/0x37 与 FF00 需要）
         *   其它  → Level 1（未知子功能也放行，方便测试仪试协议）
         * 一律给 1 会让 Boot 的编程会话永远解不开（分发器按 level >= 需求门限判）。
         *
         * 不校验 key 内容、不要求"先取 seed"，避免脚本出现顺序依赖；
         * 进入本分支即计数 `sec_bench_pass`，用来证明"当前 27 不构成任何真实防护"。
         *
         * TODO(量产必做，见 doc/bcm_frame/40-记录/评审/福田诊断规范对照与方案修订-2026-11-03.md)：
         *   1. 按 OEM 规范实现真 seed/key 算法（DiagData 只给了 SeedLength = 4 bytes，
         *      算法未提供，需向福田索取）；
         *   2. 关闭 `CONFIG_UDS_SEC_BENCH_PASS`，回到下方严格路径；
         *   3. 严格路径的 Level 3 目前**没有实现**（`uds_validate_key` 恒 false，
         *      且只认 01/02），量产前必须补齐 03/04；
         *   4. 分发器用的是 `securityLevel < svc->security`，即 Level 3 顺带满足
         *      Level 1 —— 真算法上线时要改成按等级精确匹配，否则"解锁刷写"等于
         *      "解锁所有 Level 1 服务"。
         */
        uint8_t level = ((sub == 3U) || (sub == 4U)) ? 3U : 1U;
        if ((sub & 1U) != 0U) {          /* 奇数 = requestSeed */
            obj->seed_valid = false;
            uds_generate_seed(obj, &response[2]);
            obj->seed_valid = Uds_PositiveResponse(obj, response, 6U);
        } else if (Uds_PositiveResponse(obj, response, 2U)) {
            obj->securityLevel = level;
            obj->failed_keys = 0U;
            obj->seed_valid = false;
            obj->sec_bench_pass++;
        } else {
            /* 发送被拒：不产生解锁（不能"发失败也算过"）。 */
        }
        return UDS_RES_DONE;
    }
    if ((sub != 1U) && (sub != 2U)) {
        (void)Uds_NegativeResponse(obj, 0x27U, 0x12U);
    } else if (((sub == 1U) && (len != 2U)) || ((sub == 2U) && (len != 6U))) {
        (void)Uds_NegativeResponse(obj, 0x27U, 0x13U);
    } else if (sub == 1U) {
        obj->seed_valid = false;
        uds_generate_seed(obj, &response[2]);
        obj->seed_valid = Uds_PositiveResponse(obj, response, 6U);
    } else if (!obj->seed_valid) {
        (void)Uds_NegativeResponse(obj, 0x27U, 0x24U);
    } else {
        obj->seed_valid = false;
        if (uds_validate_key(obj)) {
            if (Uds_PositiveResponse(obj, response, 2U)) {
                obj->securityLevel = 1U;
                obj->failed_keys = 0U;
            }
        } else {
            obj->failed_keys++;
            if (obj->failed_keys >= UDS_REF_SEC_ATTEMPTS) {
                obj->delay_valid = true;
                obj->delay_started_ms = now;
                (void)Uds_NegativeResponse(obj, 0x27U, 0x36U);
            } else {
                (void)Uds_NegativeResponse(obj, 0x27U, 0x35U);
            }
        }
    }
    (void)op;
    return UDS_RES_DONE;
}
