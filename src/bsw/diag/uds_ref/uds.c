/**
 * @file    uds.c
 * @brief   参考 UDS 移植 —— **事务驱动核心**（取请求 → 分发 → 跨拍推进 → 发送）
 *
 * @details 本文件在 V2.0.0 做了根契约重写：V1.x 的模型是"分发器调服务，服务必须当场
 *          把响应用 `Uds_PositiveResponse` 发出去"，**没有"没做完"这个状态**。
 *          那个模型下 0x34/0x36/0x37 写不出来——擦一个 bank 要几秒，只能要么阻塞、
 *          要么返回正响应撒谎（T35 判据明令禁止）。
 *
 *          V2.0 改成三段式：
 *
 * @code
 *   ① 取请求     rx_take 拿一整条请求（或取上一次没派完的）
 *   ② 分发       SID 查表 → 长度 → 会话 → 安全 → 以 UDS_OP_INITIAL 调服务
 *   ③ 推进       服务返回 DONE / PENDING / RCRRP：
 *                  DONE    → 服务已备好响应，本拍结束
 *                  PENDING → 不发帧；把请求留在 payload 里，下拍以 UDS_OP_PENDING 再调
 *                  RCRRP   → 先发一帧 7F <sid> 78 续命，再按 PENDING 处理
 * @endcode
 *
 * @section UDS_CORE_RCRRP 0x78 的发送**不走 waiting_tx**
 *
 * `waiting_tx` 那条路带着副作用（成功后提交候选会话、置 reset_ready），
 * 那是给"终态响应"用的。0x78 只是中间帧，**不能触发会话提交**，否则一次长擦除
 * 会把编程会话提前提交/清退掉。所以 `uds_emit_rcrrp()` 直接调 `tx_send`，
 * 只靠 `tx_busy()` 做节奏门；它产生的确认会被 `Uds_TxConfirmation` 忽略
 * （"无在途时忽略"是既有语义，正好用得上）。
 *
 * @section UDS_CORE_BLOCK 事务期间拒收新请求
 *
 * `Uds_RxIndication` 在 `txn_active` 时返回 false。理由：0x36 的块序号是**严格顺序**的，
 * 允许测试仪在上一块没写完时塞下一块，只会让 payload 被覆盖、事务状态错乱。
 * 拒收后测试仪会重发，代价远小于"块序号跳号"。
 *
 * @author  binbina
 * @version V2.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 * | V2.0.0 | 2026-11-03 | binbina | 根契约重写：分发/会话/安全抽成 uds_dispatch；新增跨拍事务与 0x78 发送 |
 */
#include "uds.h"
#include <string.h>

void Uds_Init(UdsType *obj, const Uds_ParamsType *params)
{
    if (obj != NULL) {
        (void)memset(obj, 0, sizeof(*obj));
        if ((params != NULL) && (params->s3Server_ms != 0U)) {
            obj->params = *params;
            obj->session = UDS_SESSION_DEFAULT;
            obj->seed_state = 0x6D2B79F5UL;
            obj->active = true;
        }
    }
}

bool Uds_BindTransport(UdsType *obj, const uds_tp_t *tp)
{
    if ((obj == NULL) || !obj->active || obj->waiting_tx || obj->txn_active ||
        (obj->request_len != 0U) ||
        (tp == NULL) || (tp->now_ms == NULL) || (tp->rx_take == NULL) ||
        (tp->tx_send == NULL) || (tp->tx_busy == NULL)) {
        return false;
    }
    obj->tp = *tp;
    obj->last_activity_ms = tp->now_ms(tp->user);
    return true;
}

bool Uds_RxIndication(UdsType *obj, const uint8_t *data, uint16_t len, bool is_func)
{
    if ((obj == NULL) || !obj->active || (obj->tp.now_ms == NULL) ||
        (data == NULL) || (len == 0U) || (len > UDS_MAX_PAYLOAD_SIZE) ||
        (obj->request_len != 0U) || obj->waiting_tx || obj->txn_active ||
        obj->reset_pending || obj->reset_ready) {
        return false;
    }
    (void)memcpy(obj->payload, data, len);
    obj->request_len = len;
    obj->isFuncAddr = is_func;
    return true;
}

/* 移植自 ref/middleware_cva/uds/stack/uds.h；修改点：返回受理结果并记录失败。 */
bool Uds_PositiveResponse(UdsType *obj, const uint8_t *data, uint16_t len)
{
    if (obj->suppressPosRsp) {
        return true;
    }
    obj->waiting_tx = true;
    obj->tx_done = false;
    obj->tx_success = false;
    if (!obj->tp.tx_send(obj->tp.user, data, len)) {
        obj->waiting_tx = false;
        obj->tx_faults++;
        return false;
    }
    return true;
}

/* 移植自 ref/middleware_cva/uds/stack/uds.h；保留功能寻址 NRC 过滤要点。 */
bool Uds_NegativeResponse(UdsType *obj, uint8_t sid, uint8_t nrc)
{
    const uint8_t response[3] = {0x7FU, sid, nrc};
    bool suppressed = obj->suppressPosRsp;
    bool accepted;
    if (obj->isFuncAddr && ((nrc == 0x11U) || (nrc == 0x12U) || (nrc == 0x31U) ||
        (nrc == 0x7EU) || (nrc == 0x7FU))) {
        return true;
    }
    obj->suppressPosRsp = false;
    accepted = Uds_PositiveResponse(obj, response, 3U);
    obj->suppressPosRsp = suppressed;
    return accepted;
}

void Uds_TxConfirmation(UdsType *obj, bool success)
{
    if ((obj != NULL) && obj->waiting_tx && !obj->tx_done) {
        obj->tx_done = true;
        obj->tx_success = success;
        if (!success) {
            obj->tx_faults++;
        }
    }
}

bool Uds_SetFlashPort(UdsType *obj, const uds_flash_t *flash)
{
    if ((obj == NULL) || !obj->active || obj->txn_active || obj->waiting_tx) {
        return false;
    }
    obj->flash = flash;
    return true;
}

static void uds_commit_session(UdsType *obj, uint8_t session)
{
    /* 离开编程会话时，任何"下载中"都必须作废：测试仪已经不打算刷了，
     * 留着 state 会让下一个 0x36 往半擦的区里写。 */
    if ((session != UDS_SESSION_PROGRAMMING) &&
        (obj->download.state == UDS_DL_ACTIVE)) {
        obj->download.state = UDS_DL_IDLE;
        if ((obj->flash != NULL) && (obj->flash->abort != NULL)) {
            obj->flash->abort(obj->flash->user);
        }
    }
    obj->session = session;
    obj->securityLevel = 0U;
    obj->seed_valid = false;
    obj->last_activity_ms = obj->tp.now_ms(obj->tp.user);
}

/**
 * @brief 发一帧 `7F <sid> 78` 给测试仪续命
 * @note  **不设 waiting_tx**：见文件头 @ref UDS_CORE_RCRRP。
 */
static void uds_emit_rcrrp(UdsType *obj, uint8_t sid)
{
    const uint8_t response[3] = {0x7FU, sid, UDS_NRC_RESPONSE_PENDING};
    if (!obj->tp.tx_send(obj->tp.user, response, 3U)) {
        obj->tx_faults++;
    }
}

/**
 * @brief 推进一拍的未完成事务
 * @details 只有在 `tx_busy()` 为假时才进来（由 Uds_Run 保证），
 *          所以上一次的 0x78 或终态响应一定已经出队。
 */
static void uds_step_txn(UdsType *obj)
{
    Uds_ResultType result;

    if ((obj->txn_service == NULL) || (obj->txn_service->service == NULL)) {
        obj->txn_active = false;
        return;
    }
    result = obj->txn_service->service(obj, obj->payload, obj->txn_len, UDS_OP_PENDING);
    if (result == UDS_RES_DONE) {
        obj->txn_active = false;
        obj->txn_service = NULL;
    } else if (result == UDS_RES_RCRRP) {
        uds_emit_rcrrp(obj, obj->txn_sid);
    } else {
        /* UDS_RES_PENDING：本拍不发任何帧，下拍再来。 */
    }
}

/**
 * @brief 把一条请求交给服务表处理
 * @details 校验顺序：**SID → 最小长度 → 会话 → 安全**。
 *          顺序不能变：长度不足时读 `request[1]` 越界；会话不满足时先回安全 NRC
 *          会把"这个会话根本不支持该服务"误报成"你没解锁"。
 */
static void uds_dispatch(UdsType *obj, const uint8_t *request, uint16_t len)
{
    const Uds_ServiceType *svc = NULL;
    Uds_ResultType result;
    uint16_t i;

    for (i = 0U; i < obj->service_num; i++) {
        if (obj->service_table[i].sid == request[0]) {
            svc = &obj->service_table[i];
            break;
        }
    }
    if (svc == NULL) {
        (void)Uds_NegativeResponse(obj, request[0], UDS_NRC_SERVICE_NOT_SUPPORTED);
        return;
    }
    if (len < svc->min_len) {
        (void)Uds_NegativeResponse(obj, request[0], UDS_NRC_INCORRECT_LENGTH);
        return;
    }
    if ((svc->session_mask != 0U) &&
        ((svc->session_mask & (uint8_t)(1U << obj->session)) == 0U)) {
        (void)Uds_NegativeResponse(obj, request[0], UDS_NRC_SERVICE_NOT_IN_SESSION);
        return;
    }
    if ((svc->security != 0U) && (obj->securityLevel < svc->security)) {
        (void)Uds_NegativeResponse(obj, request[0], UDS_NRC_SECURITY_ACCESS_DENIED);
        return;
    }

    obj->suppressPosRsp = svc->sub_function && ((request[1] & 0x80U) != 0U);
    result = svc->service(obj, request, len, UDS_OP_INITIAL);
    if (result == UDS_RES_DONE) {
        return;
    }

    /* 未完成：登记事务。请求体必须留一份——下拍的入参就是它，不能指望调用方还留着。 */
    obj->txn_active = true;
    obj->txn_sid = request[0];
    obj->txn_len = len;
    obj->txn_service = svc;
    (void)memcpy(obj->payload, request, len);
    if (result == UDS_RES_RCRRP) {
        uds_emit_rcrrp(obj, request[0]);
    }
}

/* 移植自 ref/middleware_cva/uds/stack/uds.c 的 SID 查表分发及 S3 回默认要点。
 * 修改点：先校验最小长度再读子功能；响应成功且清退后提交候选状态；
 * V2.0 起把分发抽成 uds_dispatch，并在其前面插入事务推进。
 */
void Uds_Run(UdsType *obj)
{
    uint8_t request[UDS_MAX_PAYLOAD_SIZE];
    uint16_t len = 0U;
    bool is_func = false;
    uint32_t now;

    if ((obj == NULL) || !obj->active || (obj->tp.now_ms == NULL)) {
        return;
    }
    now = obj->tp.now_ms(obj->tp.user);

    if (obj->waiting_tx) {
        if (!obj->tx_done || obj->tp.tx_busy(obj->tp.user)) {
            return;
        }
        obj->waiting_tx = false;
        if (obj->tx_success) {
            if (obj->candidate_session != 0U) {
                uds_commit_session(obj, obj->candidate_session);
            }
            obj->reset_ready = obj->reset_pending;
        }
        obj->candidate_session = 0U;
        obj->reset_pending = false;
        obj->last_activity_ms = now;
    }
    if (obj->candidate_session != 0U) {
        uds_commit_session(obj, obj->candidate_session);
        obj->candidate_session = 0U;
    }
    if (obj->reset_pending && !obj->tp.tx_busy(obj->tp.user)) {
        obj->reset_pending = false;
        obj->reset_ready = true;
    }
    if (obj->reset_pending || obj->reset_ready) {
        return;
    }

    /* 事务优先：在做完之前不接受任何新请求，也不让 S3 把会话收走。
     * 后者很关键——一次 448 KiB 擦除几秒，S3 只有 5 s，不挡住就会「擦到一半掉回默认会话」。 */
    if (obj->txn_active) {
        if (!obj->tp.tx_busy(obj->tp.user)) {
            uds_step_txn(obj);
        }
        obj->last_activity_ms = now;
        return;
    }

    if ((obj->session != UDS_SESSION_DEFAULT) &&
        ((uint32_t)(now - obj->last_activity_ms) >= obj->params.s3Server_ms)) {
        uds_commit_session(obj, UDS_SESSION_DEFAULT);
    }
    if (obj->tp.tx_busy(obj->tp.user)) {
        return;
    }
    if (obj->request_len != 0U) {
        len = obj->request_len;
        is_func = obj->isFuncAddr;
        (void)memcpy(request, obj->payload, len);
        obj->request_len = 0U;
    } else if (!obj->tp.rx_take(obj->tp.user, request, UDS_MAX_PAYLOAD_SIZE,
        &len, &is_func)) {
        return;
    } else {
        /* 端口已交付并归还完整请求。 */
    }
    if ((len == 0U) || (len > UDS_MAX_PAYLOAD_SIZE)) {
        obj->tx_faults++;
        return;
    }
    obj->isFuncAddr = is_func;
    obj->suppressPosRsp = false;
    obj->last_activity_ms = now;
    uds_dispatch(obj, request, len);
}
