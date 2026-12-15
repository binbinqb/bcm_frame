/**
 * @file cantp_port_bcm.c
 * @brief CanTp 与 CanIf 的静态平台适配；尚未上板验证。
 * @details CAN0 单控制器，TP 链路直连。同一通信任务串行调用，回调禁止重入核心。
 * @author binbina
 * @version V1.3.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.3.0 | 2026-11-01 | binbina | A17：补"交付后占用"的监督（`app_stuck`）。`bcm_done` 清掉 `leased` 后
 * |      |      |      | 2 s 预算不再覆盖该缓冲，上层不 release 会永久占住端点；不抢缓冲（会读到已交付的内存），
 * |      |      |      | 改为独立计时 + 一次性告警 |
 * | V1.2.0 | 2026-11-01 | binbina | A2 语义裁定：确认时刻用回调执行时刻（T14 §4.6.1），补误差上界说明；逻辑不变 |
 * | V1.1.0 | 2026-11-01 | binbina | 增加 UDS 锁存泵、保留租约与响应墓碑 |
 * | V1.0.0 | 2026-11-01 | binbina | 建立复制发送、确认关联、租约与延迟回显 |
 */
#include <cantp_port_bcm.h>
#include "cantp_bcm_bridge.h"

#include <string.h>
#include "canif.h"
#include "hal_can.h"
#include "hal_systick.h"
#include "periph/cfg_cantp.h"

/* **TX 映射的数组上界**（不是 SDU 槽数，槽数是 CANTP_BCM_SLOT_COUNT）。
 * 产品配置用 3 条；留到 4 是为了让主机用例能摆出"2 收 + 2 发"的拓扑
 * （cantp_unique 要求 4 个互不相同的 npdu 才能做到），否则那条用例会
 * 因为"配不出合法表"而失去覆盖。校验按 `s_tx_num > 上界` 拒绝，不要求相等。 */
#define CANTP_BCM_TX_COUNT (4U)
#define CANTP_BCM_RX_COUNT (2U)

typedef struct {
    uint8_t data[CANTP_BCM_BUFFER_SIZE]; /**< 每槽独占静态载荷。 */
    const uint8_t *source; /**< TX 不可变源，正常始终指向本槽 data。 */
    uint32_t generation; /**< 当前租约所属事务。 */
    uint32_t length; /**< 已准备的完整载荷长度。 */
    bool leased; /**< 仅成功获取后置位，唯一终态归还。 */
    bool echo_pending; /**< RX 已完成，暂时保护载荷直至 echo 泵复制。 */
    bool uds_held; /**< 完整请求已借给 UDS，release 前不可覆盖。 */
    bool pending_begin; /**< O(1) 接收开始锁存。 */
    bool pending_terminal; /**< 唯一终态锁存。 */
    bool first_delivered; /**< 本响应首帧已报告。 */
    bool app_bound; /**< 本 TX 已在 transmit 前登记 token。 */
    uint32_t token; /**< 上层响应令牌；清退期间保留。 */
    uint32_t rx_at; /**< 最近成功写入数据帧的原始时刻。 */
    uint32_t begin_at; /**< 首帧原始时刻，接收总预算起点。 */
    uint32_t held_at; /**< 完整请求交给上层的时刻，交付后占用的监督起点。 */
    bool stuck_reported; /**< 交付后超预算已计数，避免每圈重复累加。 */
    cantp_sdu_ref_t app_ref; /**< 原始 TP 世代，防迟到。 */
    cantp_result_t terminal; /**< 唯一终态快照。 */
    bool prepared; /**< TX 载荷已准备、可被核心获取。 */
} cantp_bcm_buf_t;

typedef struct {
    uint8_t data[8]; /**< 本 N-PDU 暂存，受理前完成复制。 */
    uint32_t frame_token; /**< 核心令牌，只有 occupied 时有效。 */
    bool occupied; /**< 受理成功至唯一终态确认的占用。 */
} cantp_bcm_flight_t;

/* 产品槽数不得超出核心容量，固定池大小不得超过核心硬上限。 */
_Static_assert(CANTP_BCM_SLOT_COUNT <= CANTP_CAP_MAX_NSDU, "port slots exceed core capacity");
_Static_assert(CANTP_BCM_BUFFER_SIZE <= CANTP_MAX_SDU, "port buffer exceeds core SDU limit");

static cantp_bcm_buf_t s_buffers[CANTP_BCM_SLOT_COUNT];
/* 按 TX 映射索引保存；映射 TxPduId 单射，等价于稀疏 in_flight[tx_pdu]。 */
static cantp_bcm_flight_t s_flight[CANTP_BCM_TX_COUNT];
static cantp_bcm_stats_t s_stats;
static hal_status_t s_native[CANTP_BCM_SLOT_COUNT];
static const cantp_cfg_t *s_cfg;
static const cfg_cantp_tx_map_t *s_tx_map;
static const cfg_cantp_rx_map_t *s_rx_map;
static const cfg_cantp_echo_t *s_echo_map;
static uint8_t s_tx_num;
static uint8_t s_rx_num;
static uint8_t s_echo_num;
static uint32_t s_loss_epoch;
static bool s_initialized;
static const cantp_bcm_app_t *s_app;
static uint32_t s_rx_context_at;

static void bcm_app_event(void *user, const cantp_event_t *event)
{
    cantp_bcm_buf_t *buffer;
    (void)user;
    if ((s_stats.app_owner != CANTP_BCM_OWNER_UDS) || (event == NULL) ||
        (event->code != CANTP_EV_RX_STARTED) || (event->ref.sdu >= CANTP_BCM_SLOT_COUNT)) {
        return;
    }
    buffer = &s_buffers[event->ref.sdu];
    buffer->app_ref = event->ref;
    buffer->pending_begin = true;
    buffer->begin_at = s_rx_context_at;
}


static uint32_t bcm_now(void *user)
{
    (void)user;
    return hal_systick_ms();
}

static uint32_t bcm_loss(void *user, cantp_instance_id_t instance)
{
    hal_can_diag_t diag;
    (void)user;
    (void)instance;
    hal_can_get_diag(hal_can_get_ch(0U), &diag);
    return diag.rx_drop_count;
}

static bool bcm_ref_valid(const cantp_sdu_ref_t *ref)
{
    return (ref != NULL) && (ref->sdu < s_cfg->nsdu_num) &&
        (ref->instance == s_cfg->nsdus[ref->sdu].instance) &&
        ((uint8_t)ref->direction == s_cfg->nsdus[ref->sdu].direction);
}

static bool bcm_lease_valid(const cantp_sdu_ref_t *ref)
{
    return bcm_ref_valid(ref) && s_buffers[ref->sdu].leased &&
        (s_buffers[ref->sdu].generation == ref->generation);
}

static cantp_ret_t bcm_reserve(void *user, const cantp_sdu_ref_t *ref,
                               uint32_t total, uint32_t *capacity)
{
    cantp_bcm_buf_t *buffer;
    (void)user;
    if (!bcm_ref_valid(ref) || (ref->direction != CANTP_DIR_RX) || (capacity == NULL) ||
        (total == 0U) || (total > s_cfg->nsdus[ref->sdu].max_sdu)) {
        return CANTP_RET_PARAM;
    }
    buffer = &s_buffers[ref->sdu];
    if (buffer->leased || buffer->echo_pending || buffer->uds_held ||
        buffer->pending_terminal) {
        return CANTP_RET_NO_RESOURCE;
    }
    buffer->leased = true;
    buffer->generation = ref->generation;
    buffer->length = total;
    *capacity = CANTP_BCM_BUFFER_SIZE;
    return CANTP_RET_OK;
}

static cantp_ret_t bcm_write(void *user, const cantp_sdu_ref_t *ref,
                             const cantp_rx_chunk_t *chunk)
{
    (void)user;
    if (!bcm_lease_valid(ref) || (ref->direction != CANTP_DIR_RX) || (chunk == NULL) ||
        (chunk->data == NULL) || (chunk->off > s_buffers[ref->sdu].length) ||
        (chunk->len > (s_buffers[ref->sdu].length - chunk->off))) {
        return CANTP_RET_PARAM;
    }
    s_buffers[ref->sdu].rx_at = s_rx_context_at;
    (void)memcpy(&s_buffers[ref->sdu].data[chunk->off], chunk->data, chunk->len);
    return CANTP_RET_OK;
}

static cantp_ret_t bcm_acquire(void *user, const cantp_sdu_ref_t *ref, uint32_t total)
{
    cantp_bcm_buf_t *buffer;
    (void)user;
    if (!bcm_ref_valid(ref) || (ref->direction != CANTP_DIR_TX)) {
        return CANTP_RET_PARAM;
    }
    buffer = &s_buffers[ref->sdu];
    if (buffer->leased) {
        return CANTP_RET_BUSY;
    }
    if (!buffer->prepared || (total != buffer->length)) {
        return CANTP_RET_NOT_READY;
    }
    buffer->leased = true;
    buffer->generation = ref->generation;
    if (buffer->app_bound) {
        buffer->app_ref = *ref;
    }
    return CANTP_RET_OK;
}

static cantp_ret_t bcm_read(void *user, const cantp_sdu_ref_t *ref,
                            const cantp_tx_chunk_t *chunk)
{
    (void)user;
    if (!bcm_lease_valid(ref) || (ref->direction != CANTP_DIR_TX) || (chunk == NULL) ||
        (chunk->data == NULL) || (chunk->off > s_buffers[ref->sdu].length) ||
        (chunk->len > (s_buffers[ref->sdu].length - chunk->off))) {
        return CANTP_RET_PARAM;
    }
    (void)memcpy(chunk->data, &s_buffers[ref->sdu].source[chunk->off], chunk->len);
    return CANTP_RET_OK;
}

static void bcm_done(void *user, const cantp_sdu_ref_t *ref, const cantp_result_t *result)
{
    cantp_bcm_buf_t *buffer;
    (void)user;
    if (!bcm_lease_valid(ref) || (result == NULL)) {
        return;
    }
    buffer = &s_buffers[ref->sdu];
    if (s_stats.app_owner == CANTP_BCM_OWNER_UDS) {
        buffer->terminal = *result;
        if ((result->reason == CANTP_REASON_LOWER_FAILURE) &&
            (s_native[ref->sdu] != HAL_OK)) {
            buffer->terminal.lower.native_code = (int32_t)s_native[ref->sdu];
        }
        buffer->app_ref = *ref;
        buffer->pending_terminal = true;
        if ((ref->direction == CANTP_DIR_RX) && (result->reason == CANTP_REASON_OK)) {
            buffer->uds_held = true;
            /* 交付后占用的监督起点：与接收预算分开计时，否则一个耗时 1.9 s 的
             * 接收一交付就"超时"，会把正常的慢接收误报成上层不释放。 */
            buffer->held_at = hal_systick_ms();
            buffer->stuck_reported = false;
        }
    }
    buffer->leased = false;
    buffer->prepared = false;
    s_stats.done[ref->sdu]++;
    s_stats.last[ref->sdu] = *result;
    /* 核心 npdu_send 返回类型没有 native 通道，拒绝终态在此恢复 HAL 原码。
     * 成功受理后的异步确认本来就带真实 native，不作改写。 */
    if ((result->reason == CANTP_REASON_LOWER_FAILURE) &&
        (s_native[ref->sdu] != HAL_OK)) {
        s_stats.last[ref->sdu].lower.native_code = (int32_t)s_native[ref->sdu];
    }
    if ((ref->direction == CANTP_DIR_RX) && (result->reason == CANTP_REASON_OK) &&
        (s_stats.echo_enabled != 0U)) {
        buffer->echo_pending = true;
    }
}

static cantp_ret_t bcm_send(void *user, const cantp_npdu_request_t *request)
{
    uint8_t i;
    uint16_t slot;
    hal_status_t ret;
    (void)user;
    if ((request == NULL) || (request->instance != 0U) ||
        (request->data == NULL) || (request->len != 8U)) {
        return CANTP_RET_PARAM;
    }
    for (i = 0U; i < s_tx_num; i++) {
        if (s_tx_map[i].npdu == request->npdu) {
            if (s_flight[i].occupied) {
                s_stats.tx_busy++;
                return CANTP_RET_BUSY;
            }
            (void)memcpy(s_flight[i].data, request->data, request->len);
            ret = CanIf_Transmit(s_tx_map[i].canif_tx_pdu, s_flight[i].data, request->len);
            for (slot = 0U; slot < s_cfg->nsdu_num; slot++) {
                const cantp_nsdu_cfg_t *nsdu = &s_cfg->nsdus[slot];
                uint16_t tx_npdu = (nsdu->direction == CANTP_DIR_TX) ?
                    nsdu->data_npdu : nsdu->fc_npdu;
                if (tx_npdu == request->npdu) {
                    s_native[slot] = ret;
                }
            }
            if (ret == HAL_OK) {
                s_flight[i].frame_token = request->frame_token;
                s_flight[i].occupied = true;
                s_stats.tx_accepted++;
                return CANTP_RET_OK;
            }
            if (ret == HAL_ERR_CAN_TX_FULL) {
                s_stats.tx_busy++;
                return CANTP_RET_BUSY;
            }
            s_stats.tx_rejected++;
            return CANTP_RET_LOWER_FAIL;
        }
    }
    return CANTP_RET_PARAM;
}

static void bcm_confirm(canif_pdu_id_t tx_pdu_id, hal_status_t result)
{
    uint8_t i;
    cantp_confirm_event_t event;
    for (i = 0U; i < s_tx_num; i++) {
        if ((s_tx_map[i].canif_tx_pdu == tx_pdu_id) && s_flight[i].occupied) {
            event.instance = 0U;
            event.npdu = s_tx_map[i].npdu;
            event.frame_token = s_flight[i].frame_token;
            event.result.native_code = (int32_t)result;
            event.result.code = (result == HAL_OK) ? CANTP_LOWER_OK : CANTP_LOWER_FAILED;
            if (result == HAL_ERR_CAN_CANCELLED) {
                event.result.code = CANTP_LOWER_CANCELLED;
            }
            /* 确认观测时刻用**回调执行时刻**（T14 §4.6.1 裁定，2026-11-01）：
             * 确认钩子签名没有时间戳参数，硬件 ACK 只能在下一次 `hal_can_poll_all`
             * 上抛时被看到。误差上界 ≤ 1 ms（时基量化，主导）+ 60 µs（poll 间隔）
             * + 前序任务时间；该量只用于 STmin / N_As / N_Bs 的毫秒级监督。
             * 将来出现微秒级判据时必须改接口，不能沿用。 */
            event.observed_at_ms = hal_systick_ms();
            s_flight[i].occupied = false;
            if (result == HAL_OK) {
                s_stats.tx_confirmed++;
            } else {
                s_stats.tx_failed++;
            }
            cantp_tx_confirm(&event);
            return;
        }
    }
    s_stats.late_confirm++;
}

static void bcm_receive(canif_pdu_id_t rx_pdu_id, const uint8_t *data,
                         uint8_t len, uint32_t rx_at_ms)
{
    uint8_t i;
    cantp_rx_event_t event;
    for (i = 0U; i < s_rx_num; i++) {
        if (s_rx_map[i].canif_rx_pdu == rx_pdu_id) {
            event.instance = s_rx_map[i].instance;
            event.npdu = s_rx_map[i].npdu;
            event.data = data;
            event.len = len;
            event.rx_at_ms = rx_at_ms;
            event.loss_epoch = bcm_loss(NULL, event.instance);
            s_stats.rx_routed++;
            s_rx_context_at = rx_at_ms;
            cantp_rx_npdu(&event);
            return;
        }
    }
}

static const cantp_port_t s_port = {
    .user = NULL, .npdu_send = bcm_send, .now_ms = bcm_now, .rx_loss_epoch = bcm_loss,
    .sdu_reserve = bcm_reserve, .sdu_write = bcm_write, .tx_acquire = bcm_acquire,
    .sdu_read = bcm_read, .sdu_done = bcm_done, .event = bcm_app_event,
};

static bool bcm_rx_matches(uint16_t instance, uint16_t npdu)
{
    uint16_t i;
    for (i = 0U; i < s_cfg->nsdu_num; i++) {
        const cantp_nsdu_cfg_t *nsdu = &s_cfg->nsdus[i];
        if ((nsdu->instance == instance) &&
            (((nsdu->direction == CANTP_DIR_RX) && (nsdu->data_npdu == npdu)) ||
             ((nsdu->direction == CANTP_DIR_TX) && (nsdu->fc_npdu == npdu)))) {
            return true;
        }
    }
    return false;
}

static bool bcm_validate_tx_map(void)
{
    uint8_t i;
    uint8_t j;
    for (i = 0U; i < s_tx_num; i++) {
        if (s_tx_map[i].canif_tx_pdu >= CanIf_GetTxCount()) {
            return false;
        }
        for (j = 0U; j < i; j++) {
            if ((s_tx_map[i].canif_tx_pdu == s_tx_map[j].canif_tx_pdu) ||
                (s_tx_map[i].npdu == s_tx_map[j].npdu)) {
                return false;
            }
        }
    }
    return true;
}

static bool bcm_validate_rx_map(void)
{
    uint8_t i;
    uint8_t j;
    for (i = 0U; i < s_rx_num; i++) {
        if (!bcm_rx_matches(s_rx_map[i].instance, s_rx_map[i].npdu)) {
            return false;
        }
        for (j = 0U; j < i; j++) {
            if ((s_rx_map[i].canif_rx_pdu == s_rx_map[j].canif_rx_pdu) ||
                ((s_rx_map[i].instance == s_rx_map[j].instance) &&
                 (s_rx_map[i].npdu == s_rx_map[j].npdu))) {
                return false;
            }
        }
    }
    return true;
}

static bool bcm_validate_slots(void)
{
    uint16_t slot;
    uint8_t i;
    for (slot = 0U; slot < s_cfg->nsdu_num; slot++) {
        const cantp_nsdu_cfg_t *nsdu = &s_cfg->nsdus[slot];
        uint16_t tx_npdu = (nsdu->direction == CANTP_DIR_TX) ?
            nsdu->data_npdu : nsdu->fc_npdu;
        uint16_t rx_npdu = (nsdu->direction == CANTP_DIR_RX) ?
            nsdu->data_npdu : nsdu->fc_npdu;
        bool tx_found = false;
        bool rx_found = false;
        if (nsdu->max_sdu > CANTP_BCM_BUFFER_SIZE) {
            return false;
        }
        for (i = 0U; i < s_tx_num; i++) {
            if (s_tx_map[i].npdu == tx_npdu) {
                tx_found = true;
            }
        }
        for (i = 0U; i < s_rx_num; i++) {
            if ((s_rx_map[i].instance == nsdu->instance) && (s_rx_map[i].npdu == rx_npdu)) {
                rx_found = true;
            }
        }
        /* `fc_npdu == NONE` 表示**该槽不参与流控**，两个方向都合法：
         *   - RX（功能寻址）：ISO 15765-2 §10.4 只允许单帧，永不发流控；
         *   - TX（功能请求的响应）：同理只发单帧，不需要等流控。
         * 此时只要求本方向的映射存在，不要求另方向也有。
         * （cantp 核心同步规定：`max_sdu >= 8` 才强制要求 fc_npdu，两处口径一致。） */
        if (nsdu->fc_npdu == CANTP_NPDU_NONE) {
            if (nsdu->direction == CANTP_DIR_RX) {
                if (!rx_found) {
                    return false;
                }
            } else if (!tx_found) {
                return false;
            }
            continue;
        }
        if (!tx_found || !rx_found) {
            return false;
        }
    }
    return true;
}

static bool bcm_validate_echo(void)
{
    uint8_t i;
    uint8_t j;
    for (i = 0U; i < s_echo_num; i++) {
        uint16_t rx = s_echo_map[i].rx_sdu;
        uint16_t tx = s_echo_map[i].tx_sdu;
        if ((rx >= s_cfg->nsdu_num) || (tx >= s_cfg->nsdu_num) ||
            (s_cfg->nsdus[rx].direction != CANTP_DIR_RX) ||
            (s_cfg->nsdus[tx].direction != CANTP_DIR_TX) ||
            (s_cfg->nsdus[rx].max_sdu > s_cfg->nsdus[tx].max_sdu)) {
            return false;
        }
        for (j = 0U; j < i; j++) {
            if ((rx == s_echo_map[j].rx_sdu) || (tx == s_echo_map[j].tx_sdu)) {
                return false;
            }
        }
    }
    return true;
}

static bool bcm_validate(void)
{
    if ((s_cfg == NULL) || (s_cfg->instances == NULL) || (s_cfg->nsdus == NULL) ||
        (s_cfg->instance_num != 1U) || (s_cfg->instances[0].controller != 0U) ||
        (s_cfg->nsdu_num != CANTP_BCM_SLOT_COUNT) || (s_tx_map == NULL) ||
        (s_rx_map == NULL) || (s_echo_map == NULL) || (s_tx_num > CANTP_BCM_TX_COUNT) ||
        (s_rx_num != CANTP_BCM_RX_COUNT) || (s_echo_num != CANTP_BCM_RX_COUNT)) {
        return false;
    }
    return bcm_validate_tx_map() && bcm_validate_rx_map() &&
        bcm_validate_slots() && bcm_validate_echo();
}

hal_status_t CantpBcm_Init(void)
{
    hal_status_t ret;
    uint16_t i;
    if (s_initialized) {
        return HAL_OK;
    }
    s_cfg = cfg_cantp_config();
    s_tx_map = cfg_cantp_npdu_tx(&s_tx_num);
    s_rx_map = cfg_cantp_npdu_rx(&s_rx_num);
    s_echo_map = cfg_cantp_echo(&s_echo_num);
    if (!bcm_validate()) {
        return HAL_ERR_PARAM;
    }
    if (!hal_can_is_initialized(hal_can_get_ch(0U))) {
        return HAL_ERR_NOT_READY;
    }
    (void)memset(s_buffers, 0, sizeof(s_buffers));
    (void)memset(s_flight, 0, sizeof(s_flight));
    (void)memset(&s_stats, 0, sizeof(s_stats));
    (void)memset(s_native, 0, sizeof(s_native));
    for (i = 0U; i < CANTP_BCM_SLOT_COUNT; i++) {
        s_buffers[i].source = s_buffers[i].data;
    }
    if (cantp_init(s_cfg, &s_port) != CANTP_RET_OK) {
        return HAL_ERR_PARAM;
    }
    ret = CanIf_RegisterRxLink(CANIF_LINK_TP, bcm_receive);
    if (ret == HAL_OK) {
        ret = CanIf_RegisterTxConfirm(CANIF_LINK_TP, bcm_confirm);
    }
    if (ret != HAL_OK) {
        /* 未启动控制器，不存在请求；清理核心后让装配停止。 */
        (void)cantp_shutdown();
        return ret;
    }
    s_loss_epoch = bcm_loss(NULL, 0U);
    s_initialized = true;
    return HAL_OK;
}

static bool bcm_tx_idle(uint16_t sdu)
{
    cantp_channel_status_t status;
    return (cantp_get_status(sdu, CANTP_DIR_TX, &status) == CANTP_RET_OK) &&
        (status.state == CANTP_ST_IDLE) && (status.lower_quiescent != 0U) &&
        !s_buffers[sdu].leased;
}

static void bcm_echo_pump(void)
{
    uint8_t i;
    for (i = 0U; i < s_echo_num; i++) {
        uint16_t rx = s_echo_map[i].rx_sdu;
        uint16_t tx = s_echo_map[i].tx_sdu;
        cantp_bcm_buf_t *source = &s_buffers[rx];
        cantp_bcm_buf_t *target = &s_buffers[tx];
        if (source->echo_pending) {
            source->echo_pending = false;
            if ((s_stats.echo_enabled != 0U) && bcm_tx_idle(tx)) {
                (void)memcpy(target->data, source->data, source->length);
                target->source = target->data;
                target->length = source->length;
                target->prepared = true;
                if (cantp_transmit(tx, target->length) == CANTP_RET_OK) {
                    s_stats.echo_sent++;
                } else {
                    target->prepared = false;
                    s_stats.echo_dropped++;
                }
            } else {
                s_stats.echo_dropped++;
            }
        }
    }
}

static void bcm_app_pump(void)
{
    uint16_t i;
    if ((s_stats.app_owner != CANTP_BCM_OWNER_UDS) || (s_app == NULL)) {
        return;
    }
    for (i = 0U; i < s_cfg->nsdu_num; i++) {
        cantp_bcm_buf_t *b = &s_buffers[i];
        cantp_channel_status_t status;
        bool rx = s_cfg->nsdus[i].direction == CANTP_DIR_RX;
        if (b->pending_begin) {
            b->pending_begin = false;
            s_app->begin(&b->app_ref);
        }
        if (rx && b->leased &&
            ((uint32_t)(hal_systick_ms() - b->begin_at) >= 2000U)) {
            cantp_ret_t ret = cantp_cancel_rx(i, CANTP_CANCEL_EXTERNAL);
            if (ret == CANTP_RET_OK) {
                s_stats.app_timeout++;
            }
        }
        /* ★ 交付后占用的监督（U2 评审 A17）：请求可能"先完成、后交付"，`bcm_done`
         *   已经把 `leased` 清掉，于是 2 s 预算对它不再生效——上层若迟迟不 release，
         *   该端点会被永久占住（新请求全被 `bcm_reserve` 拒绝）。
         *   **但不能在这里抢缓冲**：数据已经借出去了（`endpoint->request` 正指着它），
         *   强收会让上层读到被覆盖的内容。所以只做**可观测告警**，释放责任仍在上层
         *   （UDS 的单请求缓冲语义，见 T16a 合同补充 R-2）。 */
        if (rx && b->uds_held && !b->stuck_reported &&
            ((uint32_t)(hal_systick_ms() - b->held_at) >= 2000U)) {
            b->stuck_reported = true;
            s_stats.app_stuck++;
        }
        if (!rx && b->app_bound && !b->first_delivered &&
            (cantp_get_status(i, CANTP_DIR_TX, &status) == CANTP_RET_OK) &&
            (status.generation == b->app_ref.generation) && (status.first_frame_acked != 0U)) {
            b->first_delivered = true;
            s_app->first(i, b->token, status.first_acked_at_ms);
        }
        if (b->pending_terminal) {
            b->pending_terminal = false;
            if (rx) {
                s_stats.app_delivered++;
                s_app->received(&b->app_ref, &b->terminal, b->data, b->length, b->rx_at);
            } else if (b->app_bound) {
                s_app->done(i, b->token, &b->terminal);
            }
        }
    }
}

void CantpBcm_MainFunction(void)
{
    uint32_t now;
    uint32_t epoch;
    if (!s_initialized) {
        return;
    }
    now = hal_systick_ms();
    cantp_lower_serviced(0U, now);
    epoch = bcm_loss(NULL, 0U);
    if (epoch != s_loss_epoch) {
        s_loss_epoch = epoch;
        s_stats.loss_changes++;
        cantp_lower_rx_loss(0U, epoch);
    }
    cantp_main();
    bcm_app_pump();
    bcm_echo_pump();
}

cantp_ret_t CantpBcm_SendPattern(uint16_t sdu, uint16_t len, uint8_t seed)
{
    uint16_t i;
    cantp_bcm_buf_t *buffer;
    if (!s_initialized) {
        return CANTP_RET_NOT_INIT;
    }
    if (s_stats.app_owner == CANTP_BCM_OWNER_UDS) {
        return CANTP_RET_NOT_SUPPORTED;
    }
    if ((sdu >= s_cfg->nsdu_num) || (s_cfg->nsdus[sdu].direction != CANTP_DIR_TX) ||
        (len == 0U)) {
        return CANTP_RET_PARAM;
    }
    if (len > s_cfg->nsdus[sdu].max_sdu) {
        return CANTP_RET_OVERFLOW;
    }
    if (!bcm_tx_idle(sdu)) {
        return CANTP_RET_BUSY;
    }
    buffer = &s_buffers[sdu];
    for (i = 0U; i < len; i++) {
        buffer->data[i] = (uint8_t)(((uint32_t)seed + i) & 0xFFU);
    }
    buffer->source = buffer->data;
    buffer->length = len;
    buffer->prepared = true;
    return cantp_transmit(sdu, len);
}

void CantpBcm_EchoSet(bool enabled)
{
    uint16_t i;
    if (s_stats.app_owner == CANTP_BCM_OWNER_UDS) {
        enabled = false;
    }
    s_stats.echo_enabled = enabled ? 1U : 0U;
    if (!enabled) {
        for (i = 0U; i < CANTP_BCM_SLOT_COUNT; i++) {
            if (s_buffers[i].echo_pending) {
                s_buffers[i].echo_pending = false;
                s_stats.echo_dropped++;
            }
        }
    }
}

void CantpBcm_GetStats(cantp_bcm_stats_t *out)
{
    if (out != NULL) {
        *out = s_stats;
    }
}

cantp_ret_t CantpBcm_RegisterApp(const cantp_bcm_app_t *app)
{
    if (s_stats.app_owner == CANTP_BCM_OWNER_UDS) {
        return CANTP_RET_BUSY;
    }
    if ((app == NULL) || (app->begin == NULL) || (app->received == NULL) ||
        (app->first == NULL) || (app->done == NULL)) {
        return CANTP_RET_PARAM;
    }
    s_app = app;
    return CANTP_RET_OK;
}

cantp_ret_t CantpBcm_SetAppOwner(cantp_bcm_owner_t owner)
{
    uint16_t i;
    if (!s_initialized) {
        return CANTP_RET_NOT_INIT;
    }
    if ((owner != CANTP_BCM_OWNER_TEST) && (owner != CANTP_BCM_OWNER_UDS)) {
        return CANTP_RET_PARAM;
    }
    if (s_stats.app_owner == CANTP_BCM_OWNER_UDS) {
        return (owner == CANTP_BCM_OWNER_UDS) ? CANTP_RET_OK : CANTP_RET_BUSY;
    }
    if ((owner == CANTP_BCM_OWNER_UDS) && (s_app == NULL)) {
        return CANTP_RET_PARAM;
    }
    for (i = 0U; i < s_cfg->nsdu_num; i++) {
        cantp_channel_status_t status;
        if ((cantp_get_status(i, (cantp_direction_t)s_cfg->nsdus[i].direction,
            &status) != CANTP_RET_OK) || (status.active != 0U) ||
            (status.lower_quiescent == 0U) || s_buffers[i].leased ||
            s_buffers[i].uds_held || s_buffers[i].echo_pending) {
            return CANTP_RET_BUSY;
        }
    }
    s_stats.app_owner = (uint8_t)owner;
    if (owner == CANTP_BCM_OWNER_UDS) {
        CantpBcm_EchoSet(false);
    }
    return CANTP_RET_OK;
}

cantp_ret_t CantpBcm_CopyResponse(uint16_t sdu, uint32_t token,
    const uint8_t *data, uint32_t len)
{
    cantp_bcm_buf_t *b;
    cantp_ret_t ret;
    if (!s_initialized || (s_stats.app_owner != CANTP_BCM_OWNER_UDS) ||
        (sdu >= s_cfg->nsdu_num) || (s_cfg->nsdus[sdu].direction != CANTP_DIR_TX) ||
        (data == NULL) || (len == 0U) || (len > s_cfg->nsdus[sdu].max_sdu) || (token == 0U)) {
        return CANTP_RET_PARAM;
    }
    if (!bcm_tx_idle(sdu) || s_buffers[sdu].pending_terminal) {
        return CANTP_RET_BUSY;
    }
    b = &s_buffers[sdu];
    (void)memcpy(b->data, data, len);
    b->source = b->data;
    b->length = len;
    b->prepared = true;
    b->token = token;
    b->app_bound = true;
    b->first_delivered = false;
    ret = cantp_transmit(sdu, len);
    if ((ret == CANTP_RET_OK) || b->pending_terminal) {
        return CANTP_RET_OK;
    }
    b->app_bound = false;
    b->prepared = false;
    return ret;
}

cantp_ret_t CantpBcm_CancelResponse(uint16_t sdu, uint32_t token)
{
    if (!s_initialized || (sdu >= s_cfg->nsdu_num) || !s_buffers[sdu].app_bound ||
        (s_buffers[sdu].token != token)) {
        return CANTP_RET_NO_DATA;
    }
    return cantp_cancel_tx(sdu, CANTP_CANCEL_EXTERNAL);
}

cantp_ret_t CantpBcm_ResponseStatus(uint16_t sdu, uint32_t token,
    cantp_channel_status_t *status)
{
    cantp_ret_t ret;
    if (!s_initialized || (sdu >= s_cfg->nsdu_num) || (status == NULL)) {
        return CANTP_RET_PARAM;
    }
    if ((token != 0U) && (!s_buffers[sdu].app_bound || (token != s_buffers[sdu].token))) {
        return CANTP_RET_NO_DATA;
    }
    ret = cantp_get_status(sdu, CANTP_DIR_TX, status);
    if ((ret == CANTP_RET_OK) && (token != 0U) &&
        (status->generation != s_buffers[sdu].app_ref.generation)) {
        return CANTP_RET_NO_DATA;
    }
    return ret;
}

cantp_ret_t CantpBcm_ReleaseRequest(uint16_t sdu, uint32_t generation)
{
    if (!s_initialized || (sdu >= s_cfg->nsdu_num) || !s_buffers[sdu].uds_held ||
        (s_buffers[sdu].generation != generation)) {
        s_stats.app_release_miss++;
        return CANTP_RET_NO_DATA;
    }
    s_buffers[sdu].uds_held = false;
    s_buffers[sdu].stuck_reported = false;   /* 归还成功：下一次超时重新计数 */
    return CANTP_RET_OK;
}
