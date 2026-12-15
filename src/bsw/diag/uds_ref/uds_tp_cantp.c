/**
 * @file uds_tp_cantp.c
 * @brief T16a 参考 UDS 移植：T14b 完整请求租约与 TX 终态桥。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.1.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.1.0 | 2026-11-01 | binbina | 修复位屏障死锁（U2 评审 A16）：复位期间两个实例都必须推进，
 * |      |      |      | 否则另一端的 `waiting_tx` 无清除点 ⇒ `all_quiet` 永假、复位永久挂起；
 * |      |      |      | 同时 `uds_rx_take` 在 `s_resetting` 期间拒收，防止借推进开新作业 |
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#include "uds_ref_bcm.h"
#include <string.h>
#include "uds_user.h"
#include "cantp_port_bcm.h"

#if defined(CONFIG_BOOTLOADER)
#include "boot_flash.h"     /* BootFlash_Port —— 0x34/0x36/0x37 的落盘后端 */
#include "boot_state.h"     /* BootState_* —— 填 F1F0 槽信息 DID */
#else
#include "boot_req.h"       /* boot_req_arm —— App 的 11 01 就是"请求进 Boot" */
#include "boot_slot.h"      /* BootSlot_Current —— 本槽号（不在此层读 VTOR） */
#endif
#include "cantp_bcm_bridge.h"
#include "hal_systick.h"
#include "hal_reset.h"
#include "periph/cfg_cantp.h"

typedef struct {
    uint16_t rx_sdu; /**< 0 std，2 ext；初始化时校验真实配置。 */
    uint16_t tx_sdu; /**< 1 std，3 ext。 */
    UdsType *obj; /**< 独占参考实例。 */
    const uint8_t *request; /**< T14b 租约，rx_take 或拒绝时释放。 */
    uint16_t length; /**< 完整请求字节数。 */
    uint32_t generation; /**< RX 租约世代。 */
    uint32_t token; /**< TX 墓碑令牌，零为尚未发送。 */
} UdsRef_EndpointType;

static UdsType s_uds[2];
static UdsRef_EndpointType s_endpoints[] = {
    {.rx_sdu = 0U, .tx_sdu = 1U, .obj = &s_uds[0], .request = NULL,
     .length = 0U, .generation = 0U, .token = 0U},
    {.rx_sdu = 2U, .tx_sdu = 3U, .obj = &s_uds[1], .request = NULL,
     .length = 0U, .generation = 0U, .token = 0U}
};
static uds_ref_bcm_stats_t s_stats;
static bool s_initialized;
static bool s_resetting;
static bool s_reset_called;
_Static_assert(sizeof(s_uds) / sizeof(s_uds[0]) == 2U, "two UDS instances required");
_Static_assert(sizeof(s_endpoints) / sizeof(s_endpoints[0]) == 2U, "two endpoints required");
/* 单条请求必须能容下 1 KB 块：Q/FT R487 §9.14.3.5 规定 maxNumberOfBlockLength
 * **≥1 KB 且含 SID 与块序号 2 字节**，所以 UDS_MAX_PAYLOAD_SIZE 不得小于 1024。 */
_Static_assert(sizeof(s_uds[0].payload) >= 1024U, "payload must hold a 1 KB block");

static UdsRef_EndpointType *uds_endpoint(uint16_t sdu, bool rx)
{
    uint16_t i;
    for (i = 0U; i < 2U; i++) {
        if ((rx ? s_endpoints[i].rx_sdu : s_endpoints[i].tx_sdu) == sdu) {
            return &s_endpoints[i];
        }
    }
    return NULL;
}

static void uds_release(uint16_t sdu, uint32_t generation)
{
    if (CantpBcm_ReleaseRequest(sdu, generation) != CANTP_RET_OK) {
        s_stats.faults++;
    }
}

static void uds_app_begin(const cantp_sdu_ref_t *ref)
{
    (void)ref;
    /* 完整请求前不交付；分段超时和缓冲所有权由 T14b 唯一维护。 */
}

static void uds_app_received(const cantp_sdu_ref_t *ref, const cantp_result_t *result,
    const uint8_t *data, uint32_t len, uint32_t completed_at)
{
    UdsRef_EndpointType *endpoint = uds_endpoint(ref->sdu, true);
    (void)completed_at;
    if (result->reason != CANTP_REASON_OK) {
        s_stats.faults++;
        return;
    }
    if ((endpoint == NULL) || s_resetting || (endpoint->request != NULL) ||
        endpoint->obj->waiting_tx || (endpoint->obj->request_len != 0U) ||
        (data == NULL) || (len == 0U) || (len > UDS_MAX_PAYLOAD_SIZE)) {
        s_stats.rejected++;
        uds_release(ref->sdu, ref->generation);
        return;
    }
    endpoint->request = data;
    endpoint->length = (uint16_t)len;
    endpoint->generation = ref->generation;
    s_stats.received++;
}

static void uds_app_first(uint16_t sdu, uint32_t token, uint32_t at)
{
    (void)sdu;
    (void)token;
    (void)at;
    /* 首帧确认不等同于完整响应成功。 */
}

static void uds_app_done(uint16_t sdu, uint32_t token, const cantp_result_t *result)
{
    UdsRef_EndpointType *endpoint = uds_endpoint(sdu, false);
    if ((endpoint != NULL) && (token == endpoint->token)) {
        Uds_TxConfirmation(endpoint->obj, result->reason == CANTP_REASON_OK);
    }
}

static const cantp_bcm_app_t s_app = {
    uds_app_begin, uds_app_received, uds_app_first, uds_app_done
};

static uint32_t uds_now(void *user)
{
    (void)user;
    return hal_systick_ms();
}

static bool uds_rx_take(void *user, uint8_t *buf, uint16_t cap,
    uint16_t *len, bool *is_func)
{
    UdsRef_EndpointType *endpoint = user;
    /* 复位已受理：两个端点都不再取新请求。此时 Uds_Run 仍要推进（见 MainFunction），
     * 但推进的目的只是清在途响应，不能借机开一个新作业。 */
    if (s_resetting) {
        return false;
    }
    if ((endpoint->request == NULL) || (endpoint->length > cap)) {
        return false;
    }
    (void)memcpy(buf, endpoint->request, endpoint->length);
    *len = endpoint->length;
    *is_func = false;
    uds_release(endpoint->rx_sdu, endpoint->generation);
    endpoint->request = NULL;
    endpoint->length = 0U;
    return true;
}

static bool uds_tx_send(void *user, const uint8_t *buf, uint16_t len)
{
    UdsRef_EndpointType *endpoint = user;
    uint32_t next;

    if (endpoint->token == 0xFFFFFFFFUL) {
        return false;       /* 令牌空间耗尽：拒绝，不回绕（回绕会与迟到确认串号） */
    }
    next = endpoint->token + 1U;
    /* ★ 只有**受理成功**才提交 token。旧实现先 `token++` 再调用，返回 BUSY 时底层
     *   并没有登记这个 token，之后查询必然 NO_DATA，而查询被当成"忙"⇒ 该端点永久
     *   等一个不存在的事务，再也发不出响应（2026-11-02 评审 P0）。 */
    if (CantpBcm_CopyResponse(endpoint->tx_sdu, next, buf, len) != CANTP_RET_OK) {
        return false;
    }
    endpoint->token = next;
    return true;
}

static bool uds_status_busy(const cantp_channel_status_t *status)
{
    return (status->active != 0U) || (status->lower_quiescent == 0U) ||
        (status->quarantined != 0U);
}

static bool uds_tx_busy(void *user)
{
    UdsRef_EndpointType *endpoint = user;
    cantp_channel_status_t tx;
    cantp_channel_status_t rx;
    cantp_ret_t ret;

    ret = CantpBcm_ResponseStatus(endpoint->tx_sdu, endpoint->token, &tx);
    if (ret == CANTP_RET_NO_DATA) {
        /* ★ 该 token 在适配器里不存在 ⇒ **没有在途事务**，不是"忙"。
         *   必须与"查询失败"分开：混为一谈会让 BUSY 拒绝后的端点永久卡死
         *   （同一缺陷的另一半，见 uds_tx_send 的说明）。 */
        (void)memset(&tx, 0, sizeof(tx));
        tx.lower_quiescent = 1U;
    } else if (ret != CANTP_RET_OK) {
        s_stats.faults++;
        return true;
    }
    if (cantp_get_status(endpoint->rx_sdu, CANTP_DIR_RX, &rx) != CANTP_RET_OK) {
        s_stats.faults++;
        return true;
    }
    return uds_status_busy(&tx) || uds_status_busy(&rx);
}

static bool uds_validate_config(void)
{
    uint16_t i;
    const cantp_cfg_t *cfg = cfg_cantp_config();
    if ((cfg == NULL) || (cfg->nsdus == NULL) || (cfg->nsdu_num != 4U)) {
        return false;
    }
    for (i = 0U; i < 2U; i++) {
        const cantp_nsdu_cfg_t *rx = &cfg->nsdus[s_endpoints[i].rx_sdu];
        const cantp_nsdu_cfg_t *tx = &cfg->nsdus[s_endpoints[i].tx_sdu];
        /* 接收侧允许物理**或功能**寻址：功能寻址的请求（10/3E/22 等）同样要进 UDS。
         * 功能槽按 ISO 15765-2 只承载单帧、不发流控，所以：
         *   - fc_npdu 必须是 NONE（而非等于 rx->data_npdu）
         *   - 容量是 SF 上限，不是 UDS_MAX_PAYLOAD_SIZE
         * 发送侧恒为物理：功能请求的响应按物理 ID 发回。 */
        const bool func = (rx->ta_type == CANTP_TA_FUNCTIONAL);
        const bool link_ok = func ? (rx->fc_npdu == CANTP_NPDU_NONE)
                                  : (rx->data_npdu == tx->fc_npdu);
        /* 功能通道**收发都只允许单帧**：测试仪的流控帧走物理请求 ID，两个 TX 槽
         * 会抢同一个 fc_npdu，而核心的流控派发不带状态过滤（命中第一个就 break）。
         * 所以功能端 tx 的容量下限是 SF 上限，不是 UDS_MAX_PAYLOAD_SIZE。 */
        const uint16_t want = func ? (uint16_t)CANTP_SF_MAX_NORMAL
                                   : (uint16_t)UDS_MAX_PAYLOAD_SIZE;
        if ((rx->direction != CANTP_DIR_RX) || (tx->direction != CANTP_DIR_TX) ||
            (rx->instance != tx->instance) || !link_ok ||
            (rx->address_format != tx->address_format) ||
            (!func && (rx->ta_type != CANTP_TA_PHYSICAL)) ||
            (tx->ta_type != CANTP_TA_PHYSICAL) ||
            (rx->max_sdu != want) || (tx->max_sdu != want)) {
            return false;
        }
    }
    return true;
}

hal_status_t UdsRefBcm_Init(void)
{
    uint16_t i;
    cantp_ret_t ret;
    if (s_initialized) {
        return HAL_OK;
    }
    if (!uds_validate_config()) {
        return HAL_ERR_PARAM;
    }
    ret = CantpBcm_RegisterApp(&s_app);
    if (ret != CANTP_RET_OK) {
        return (ret == CANTP_RET_BUSY) ? HAL_ERR_BUSY : HAL_ERR_PARAM;
    }
    for (i = 0U; i < 2U; i++) {
        uds_tp_t tp = {&s_endpoints[i], uds_now, uds_rx_take, uds_tx_send, uds_tx_busy};
        Uds_UserInit(&s_uds[i], UdsRefCfg_Params());
        if (!Uds_BindTransport(&s_uds[i], &tp)) {
            return HAL_ERR_PARAM;
        }
#if defined(CONFIG_BOOTLOADER)
        /* Boot：把"写非活动槽"的 PFlash 后端绑给下载三件套。
         * 装配顺序要求：Boot_Main 已在板级装配前完成 BootState_Init
         * （活动槽来自 Meta；Meta 无效时回落 A ⇒ 目标恒为 B）。 */
        if (!Uds_SetFlashPort(&s_uds[i], BootFlash_Port())) {
            return HAL_ERR_PARAM;
        }
#endif
    }
#if defined(CONFIG_BOOTLOADER)
    /* F1F0：告诉测试仪"活动槽 / 刷写目标槽 / 两槽状态"。
     * 测试仪在 10 02 之前用 `22 F1F0` 查一次，就知道 0x34 该给哪个地址。 */
    {
        const boot_meta_t *m = BootState_Meta();
        UdsRefCfg_SetSlotInfo(BootState_Active(), BootState_Target(),
                              m->slot[0].state, m->slot[1].state, 0U, 0U);
    }
#else
    /* App：由 bootif 层反推自己在哪个槽（本层不碰芯片头，分层门禁要求），
     * 目标槽固定 0xFF —— 刷写只发生在 Boot 里。 */
    UdsRefCfg_SetSlotInfo(BootSlot_Current(), 0xFFU,
                          0U, 0U, 0U, 0U);
#endif

    ret = CantpBcm_SetAppOwner(CANTP_BCM_OWNER_UDS);
    if (ret != CANTP_RET_OK) {
        return (ret == CANTP_RET_BUSY) ? HAL_ERR_BUSY : HAL_ERR_PARAM;
    }
    s_initialized = true;
    return HAL_OK;
}

void UdsRefBcm_MainFunction(void)
{
    uint16_t i;
    bool all_quiet = true;
    if (!s_initialized || s_reset_called) {
        return;
    }
    for (i = 0U; i < 2U; i++) {
        /* ★ 复位期间**两个实例都必须推进**：`waiting_tx` 的唯一清除点在 Uds_Run 内
         *   （`uds.c` 的确认分支），若只推进"有复位候选"的实例，另一端点一旦有在途
         *   响应就永远得不到确认 → 下面的 all_quiet 永假 → 复位永久挂起，且
         *   s_resetting 永真使 UDS 既不响应也不复位（整条诊断通道静默死锁）。
         *   新请求由 uds_rx_take 在 s_resetting 期间拒绝，不会借推进开新作业。 */
        Uds_Run(&s_uds[i]);
        if (s_uds[i].reset_pending || s_uds[i].reset_ready) {
            s_resetting = true;
        }
    }
    if (!s_resetting) {
        return;
    }
    for (i = 0U; i < 2U; i++) {
        cantp_ret_t ret = cantp_cancel_rx(s_endpoints[i].rx_sdu, CANTP_CANCEL_EXTERNAL);
        if ((ret != CANTP_RET_OK) && (ret != CANTP_RET_NO_DATA)) {
            all_quiet = false;
        }
        if (s_endpoints[i].request != NULL) {
            uds_release(s_endpoints[i].rx_sdu, s_endpoints[i].generation);
            s_endpoints[i].request = NULL;
        }
        if (uds_tx_busy(&s_endpoints[i]) || s_uds[i].waiting_tx) {
            all_quiet = false;
        }
    }
    if (all_quiet && (s_uds[0].reset_ready || s_uds[1].reset_ready)) {
        s_reset_called = true;
        s_stats.reset_committed++;
#if !defined(CONFIG_BOOTLOADER)
        /* App 的 11 01 = "请进 Boot 刷写"：先把请求字写上，再复位。
         * Boot 侧只在 cause == SYS 时读它（见 boot_req_take），冷启动/看门狗
         * 复位下不会误读。 */
        boot_req_arm();
#endif
        hal_reset_system();
    } else if (!s_uds[0].reset_pending && !s_uds[0].reset_ready &&
        !s_uds[1].reset_pending && !s_uds[1].reset_ready) {
        s_resetting = false;
    } else {
        /* 响应未确认、失败未清退或另一端点仍活动，继续有限轮询。 */
    }
}

void UdsRefBcm_GetStats(uds_ref_bcm_stats_t *out)
{
    uint16_t i;
    if (out != NULL) {
        *out = s_stats;
        for (i = 0U; i < 2U; i++) {
            out->session[i] = s_uds[i].session;
            out->security[i] = s_uds[i].securityLevel;
            out->sec_bench_pass += s_uds[i].sec_bench_pass;
            out->faults += s_uds[i].tx_faults;
        }
    }
}
