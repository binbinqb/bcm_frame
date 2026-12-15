/**
 * @file cantp.c
 * @brief CanTp 分段收发、租约终态和下层清退核心。
 * @details T14 V0.6 步 2；全部状态仅由同一通信任务访问，无 ISR 共享对象。
 * @author binbina
 * @version V1.1.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 实现 SF、配置校验、确认、取消屏障与清退监督 |
 * | V1.1.0 | 2026-10-30 | binbina | 增加 FF/CF/FC、流控、分段监督与早到帧处理 |
 */
#include "cantp.h"

/** uint32 时间差比较的半周期边界；配置及派生跨度均小于此值。 */
#define CANTP_HALF_PERIOD (0x80000000UL)
/** Classic CAN 帧长。 */
#define CANTP_FRAME_LEN (8U)

typedef struct {
    cantp_channel_status_t status; /**< 公开快照 */
    cantp_sdu_ref_t ref; /**< 当前事务身份 */
    cantp_lower_result_t lower; /**< 最近下层结果 */
    uint32_t total; /**< 当前载荷长度 */
    uint32_t token; /**< 当前请求身份，跨停机保持分配器递增 */
    uint32_t epoch; /**< RX 建立时的丢帧世代 */
    uint32_t started_at_ms; /**< 事务建立时刻 */
    uint32_t attempt_at_ms; /**< 首次提交尝试时刻，BUSY 不刷新 */
    uint32_t eligible_at_ms; /**< 下一 CF 提交资格，与失败期限分开 */
    uint32_t last_cf_at_ms; /**< 上次 CF 确认观测时刻或 RX 观测时刻 */
    uint32_t stmin_ms; /**< 向上量化且覆盖时钟误差的发送间隔 */
    uint32_t early_at_ms[2]; /**< 早到 WAIT 加 CTS 的观测时刻 */
    uint8_t early_fc[2][3]; /**< 有界早到 FC，不保存借用指针 */
    uint8_t early_num; /**< 待消费早到 FC 数量 */
    uint8_t sn; /**< 下一 CF 序号 */
    uint8_t block_left; /**< 当前块剩余 CF 额度 */
    uint8_t peer_bs; /**< 对端 BS；零为无限块 */
    uint8_t waits; /**< 当前 FC 窗口已接受 WAIT 数 */
    uint8_t fc_fs; /**< 本地 FC 类型；CTS=0、OVFLW=2 */
    bool is_fc; /**< 当前暂存/在途帧是否为 FC */
    bool cf_seen; /**< 当前事务是否已有 CF */
    uint8_t frame[CANTP_FRAME_LEN]; /**< 重试保留的完整帧 */
} cantp_slot_t;

typedef struct {
    uint32_t serviced_at_ms; /**< 最近真实下层服务时刻 */
    uint32_t peak_ms; /**< 自上次 main 消费后的间隔峰值 */
    uint32_t epoch; /**< 已知真实 loss 世代 */
} cantp_instance_t;

static const cantp_cfg_t *cantp_cfg; /**< 借用配置，停机结束前有效 */
static const cantp_port_t *cantp_port; /**< 借用能力表，停机结束前有效 */
static cantp_slot_t cantp_slots[CANTP_CAP_MAX_NSDU]; /**< 静态事务槽 */
static cantp_instance_t cantp_instances[CANTP_CAP_MAX_INSTANCE]; /**< 实例运行记录 */
static uint32_t cantp_next_token; /**< 跨停机保留，避免旧确认匹配新请求 */
static bool cantp_initialized; /**< 仅成功初始化后为真 */
static bool cantp_stopping; /**< 停机后禁止新事务，仍消费确认 */

static uint8_t cantp_sf_limit(const cantp_nsdu_cfg_t *nsdu)
{
    return (nsdu->address_format == CANTP_ADDR_NORMAL) ?
        CANTP_SF_MAX_NORMAL : CANTP_SF_MAX_EXT;
}

static const cantp_timing_cfg_t *cantp_time(uint16_t sdu)
{
    return &cantp_cfg->timings[cantp_cfg->nsdus[sdu].timing];
}

static uint32_t cantp_now(void)
{
    return cantp_port->now_ms(cantp_port->user);
}

static bool cantp_elapsed(uint32_t now, uint32_t start, uint32_t span)
{
    return (uint32_t)(now - start) >= span;
}

static void cantp_emit(uint16_t sdu, cantp_event_code_t code, uint32_t value)
{
    if (cantp_port->event != NULL) {
        cantp_event_t event;
        event.code = (uint16_t)code;
        event.ref = cantp_slots[sdu].ref;
        event.value = value;
        cantp_port->event(cantp_port->user, &event);
    }
}

/** 先锁存终态与占用，再交付租约。下层仍忙时保留 token，禁止复用。 */
static void cantp_finish(uint16_t sdu, cantp_reason_t reason, cantp_cancel_cause_t cause)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    cantp_channel_status_t *status = &slot->status;
    cantp_result_t result;
    if (status->active == 0U) {
        if (slot->is_fc && ((status->state == CANTP_ST_FC_READY) ||
            (status->state == CANTP_ST_FC_PENDING))) {
            status->state = (status->lower_busy == 0U) ? CANTP_ST_IDLE : CANTP_ST_DRAIN;
            status->deadline_valid = status->lower_busy;
            status->deadline_at_ms = cantp_now() + cantp_time(sdu)->drain_ms;
        }
        return;
    }
    status->active = 0U;
    status->last_reason = reason;
    status->lower_quiescent = (status->lower_busy == 0U) ? 1U : 0U;
    status->state = (status->lower_busy == 0U) ? CANTP_ST_IDLE : CANTP_ST_DRAIN;
    status->deadline_valid = status->lower_busy;
    if (status->lower_busy != 0U) {
        status->deadline_at_ms = cantp_now() + cantp_time(sdu)->drain_ms;
    }
    result.reason = reason;
    result.cancel_cause = cause;
    result.lower = slot->lower;
    result.built = status->built;
    result.committed = status->committed;
    result.confirmed = status->confirmed;
    result.lower_quiescent = (status->lower_quiescent != 0U);
    cantp_emit(sdu, (slot->ref.direction == CANTP_DIR_TX) ?
        CANTP_EV_TX_DONE : CANTP_EV_RX_DONE,
        (slot->ref.direction == CANTP_DIR_TX) ? status->confirmed : status->committed);
    cantp_port->sdu_done(cantp_port->user, &slot->ref, &result);
}

/** 使用宽中间值校验 T1..T6；最大 STmin 采用 127 ms，避免伪造对端能力。 */
static bool cantp_valid_timing(const cantp_timing_cfg_t *t, bool fc_tx)
{
    const uint32_t spans[] = {
        t->t_ms, t->h_ms, t->q_ms, t->q_budget_ms, t->a_ms, t->c_ms,
        t->r_ms, t->r_peer_ms, t->n_as_ms, t->n_ar_ms, t->n_bs_ms, t->n_cr_ms,
        t->prepare_ms, t->fc_ms, t->peer_n_bs_ms, t->peer_n_cr_ms,
        t->block_budget_ms, t->drain_ms
    };
    uint16_t i;
    uint64_t d = (uint64_t)t->q_budget_ms + t->a_ms + t->c_ms;
    uint64_t f = (uint64_t)t->r_ms + t->t_ms + d + t->r_peer_ms;
    uint64_t w;
    uint64_t g;
    for (i = 0U; i < (sizeof(spans) / sizeof(spans[0])); i++) {
        if (spans[i] >= CANTP_HALF_PERIOD) {
            return false;
        }
    }
    if ((t->t_ms == 0U) || (t->h_ms == 0U) || (t->q_ms == 0U) ||
        (t->n_as_ms == 0U) || (t->n_bs_ms == 0U) || (t->n_cr_ms == 0U) ||
        (fc_tx && ((t->n_ar_ms == 0U) || (t->fc_ms == 0U))) ||
        (t->prepare_ms == 0U) || (t->peer_n_bs_ms == 0U) ||
        (t->peer_n_cr_ms == 0U) || (t->drain_ms == 0U)) {
        return false;
    }
    w = ((((uint64_t)127U + t->q_ms - 1U) / t->q_ms) * t->q_ms) +
        t->q_ms + t->t_ms;
    g = d + w + t->r_peer_ms;
    if ((d + t->q_ms >= t->n_as_ms) ||
        (fc_tx && (d + t->q_ms >= t->n_ar_ms)) ||
        ((f + t->q_ms) * 10U >= (uint64_t)t->peer_n_bs_ms * 9U) ||
        ((g + t->q_ms) * 10U >= (uint64_t)t->peer_n_cr_ms * 9U)) {
        return false;
    }
    /* T4 仅代数留余量；不能从声明预算推论真实复制耗时。 */
    if (((uint64_t)t->prepare_ms + t->q_ms + d >= t->n_as_ms) ||
        (fc_tx && ((uint64_t)t->fc_ms + t->q_ms + d >= t->n_ar_ms)) ||
        ((uint64_t)t->drain_ms < (uint64_t)t->h_ms + t->c_ms) ||
        (f >= CANTP_HALF_PERIOD) || (g >= CANTP_HALF_PERIOD)) {
        return false;
    }
    return true;
}

/** 三张表先验证长度和指针；后续访问只在已验证的实际条目内。 */
static bool cantp_valid_tables(const cantp_cfg_t *cfg)
{
    uint16_t i;
    uint16_t j;
    uint32_t next = 0U;
    if ((cfg->instance_num > CANTP_CAP_MAX_INSTANCE) ||
        (cfg->nsdu_num > CANTP_CAP_MAX_NSDU) ||
        (cfg->timing_num > CANTP_CAP_MAX_TIMING) ||
        ((cfg->instance_num != 0U) && (cfg->instances == NULL)) ||
        ((cfg->nsdu_num != 0U) && (cfg->nsdus == NULL)) ||
        ((cfg->timing_num != 0U) && (cfg->timings == NULL))) {
        return false;
    }
    /* 区间按归属核验，允许实例表中的区间不按地址排序。 */
    for (i = 0U; i < cfg->instance_num; i++) {
        const cantp_instance_cfg_t *inst = &cfg->instances[i];
        uint32_t end = (uint32_t)inst->first_nsdu + inst->nsdu_num;
        if ((inst->instance != i) || (end > cfg->nsdu_num)) {
            return false;
        }
        next += inst->nsdu_num;
        for (j = inst->first_nsdu; j < end; j++) {
            if (cfg->nsdus[j].instance != i) {
                return false;
            }
        }
    }
    if (next != cfg->nsdu_num) {
        return false;
    }
    for (i = 0U; i < cfg->timing_num; i++) {
        if ((cfg->timings[i].t_ms != cfg->timings[0].t_ms) ||
            !cantp_valid_timing(&cfg->timings[i], false)) {
            return false;
        }
    }
    return true;
}

static bool cantp_valid_nsdu(const cantp_cfg_t *cfg, uint16_t i)
{
    const cantp_nsdu_cfg_t *n = &cfg->nsdus[i];
    uint8_t limit = cantp_sf_limit(n);
    if ((n->sdu != i) || (n->instance >= cfg->instance_num) ||
        (n->timing >= cfg->timing_num) || (n->direction > (uint8_t)CANTP_DIR_TX) ||
        (n->address_format > CANTP_ADDR_EXTENDED) || (n->ta_type > CANTP_TA_FUNCTIONAL) ||
        (n->data_npdu == CANTP_NPDU_NONE)) {
        return false;
    }
    if ((n->max_sdu == 0U) || (n->max_sdu > CANTP_MAX_SDU) ||
        ((n->max_sdu > limit) && (n->max_sdu < 8U)) ||
        ((n->max_sdu >= 8U) && (n->fc_npdu == CANTP_NPDU_NONE))) {
        return false;
    }
    if ((n->ta_type == CANTP_TA_FUNCTIONAL) &&
        ((n->direction != (uint8_t)CANTP_DIR_RX) || (n->fc_npdu != CANTP_NPDU_NONE) ||
         (n->max_sdu > limit))) {
        return false;
    }
    if ((n->address_format == CANTP_ADDR_NORMAL) &&
        ((n->data_addr_byte != 0U) || (n->fc_addr_byte != 0U))) {
        return false;
    }
    if ((n->padding != 1U) || (n->bs != 8U) || (n->wft_max != 1U) ||
        ((n->stmin_code > 0x7FU) &&
         ((n->stmin_code < 0xF1U) || (n->stmin_code > 0xF9U)))) {
        return false;
    }
    if ((n->direction == (uint8_t)CANTP_DIR_RX) && (n->fc_npdu != CANTP_NPDU_NONE) &&
        !cantp_valid_timing(&cfg->timings[n->timing], true)) {
        return false;
    }
    return true;
}

/** 按接收职责及发送所有者分别判重；允许数据 RX 与 FC RX 同号。 */
static bool cantp_unique(const cantp_cfg_t *cfg)
{
    uint16_t i;
    uint16_t j;
    for (i = 0U; i < cfg->nsdu_num; i++) {
        const cantp_nsdu_cfg_t *a = &cfg->nsdus[i];
        for (j = (uint16_t)(i + 1U); j < cfg->nsdu_num; j++) {
            const cantp_nsdu_cfg_t *b = &cfg->nsdus[j];
            if (a->instance != b->instance) {
                continue;
            }
            if (a->direction == b->direction) {
                if ((a->data_npdu == b->data_npdu) ||
                    ((a->fc_npdu != CANTP_NPDU_NONE) && (a->fc_npdu == b->fc_npdu))) {
                    return false;
                }
            } else {
                const cantp_nsdu_cfg_t *tx =
                    (a->direction == (uint8_t)CANTP_DIR_TX) ? a : b;
                const cantp_nsdu_cfg_t *rx = (tx == a) ? b : a;
                if (tx->data_npdu == rx->fc_npdu) {
                    return false;
                }
            }
        }
    }
    return true;
}

cantp_ret_t cantp_init(const cantp_cfg_t *cfg, const cantp_port_t *port)
{
    uint16_t i;
    uint16_t j;
    uint32_t now;
    if (cantp_initialized) {
        return CANTP_RET_ALREADY_INIT;
    }
    if ((cfg == NULL) || (port == NULL)) {
        return CANTP_RET_PARAM;
    }
    if ((port->npdu_send == NULL) || (port->now_ms == NULL) ||
        (port->rx_loss_epoch == NULL) || (port->sdu_reserve == NULL) ||
        (port->sdu_write == NULL) || (port->tx_acquire == NULL) ||
        (port->sdu_read == NULL) || (port->sdu_done == NULL) || !cantp_valid_tables(cfg)) {
        return CANTP_RET_PARAM;
    }
    for (i = 0U; i < cfg->nsdu_num; i++) {
        if (!cantp_valid_nsdu(cfg, i)) {
            return CANTP_RET_PARAM;
        }
    }
    if (!cantp_unique(cfg)) {
        return CANTP_RET_PARAM;
    }
    for (i = 0U; i < cfg->nsdu_num; i++) {
        const cantp_nsdu_cfg_t *n = &cfg->nsdus[i];
        for (j = 0U; j < cfg->nsdu_num; j++) {
            const cantp_nsdu_cfg_t *owner = &cfg->nsdus[j];
            if ((owner->instance == n->instance) &&
                (owner->direction == (uint8_t)CANTP_DIR_RX) &&
                (owner->fc_npdu != CANTP_NPDU_NONE) &&
                !cantp_valid_timing(&cfg->timings[n->timing], true)) {
                return CANTP_RET_PARAM;
            }
        }
    }
    cantp_cfg = cfg;
    cantp_port = port;
    cantp_stopping = false;
    now = cantp_now();
    for (i = 0U; i < cfg->nsdu_num; i++) {
        cantp_slot_t empty = {.status = {.state = CANTP_ST_OFF}};
        cantp_slots[i] = empty;
        cantp_slots[i].status.state = CANTP_ST_IDLE;
        cantp_slots[i].status.lower_quiescent = 1U;
        cantp_slots[i].ref.instance = cfg->nsdus[i].instance;
        cantp_slots[i].ref.sdu = i;
        cantp_slots[i].ref.direction = (cantp_direction_t)cfg->nsdus[i].direction;
    }
    for (i = 0U; i < cfg->instance_num; i++) {
        cantp_instances[i].serviced_at_ms = now;
        cantp_instances[i].peak_ms = 0U;
        cantp_instances[i].epoch = port->rx_loss_epoch(port->user, i);
    }
    cantp_initialized = true;
    return CANTP_RET_OK;
}

static cantp_ret_t cantp_check(uint16_t sdu, cantp_direction_t direction)
{
    if (!cantp_initialized) {
        return CANTP_RET_NOT_INIT;
    }
    if ((sdu >= cantp_cfg->nsdu_num) ||
        (cantp_cfg->nsdus[sdu].direction != (uint8_t)direction)) {
        return CANTP_RET_PARAM;
    }
    return CANTP_RET_OK;
}

static void cantp_begin(uint16_t sdu, uint32_t total)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    cantp_channel_status_t clean = {.state = CANTP_ST_OFF};
    uint32_t generation = slot->status.generation + 1U;
    slot->status = clean;
    slot->status.state = CANTP_ST_READY;
    slot->status.active = 1U;
    slot->status.lower_quiescent = 1U;
    slot->status.generation = generation;
    slot->ref.generation = generation;
    slot->lower.code = CANTP_LOWER_OK;
    slot->lower.native_code = 0;
    slot->early_num = 0U;
    slot->sn = 1U;
    slot->block_left = 0U;
    slot->peer_bs = 0U;
    slot->waits = 0U;
    slot->is_fc = false;
    slot->cf_seen = false;
    slot->stmin_ms = 0U;
    slot->total = total;
    slot->started_at_ms = cantp_now();
    slot->attempt_at_ms = slot->started_at_ms;
}

/**
 * @brief 提交一帧
 * @param[in]  sdu       目标槽
 * @param[out] fail_code 当返回 LOWER_FAILURE 时，下层拒绝码（原样回传）
 * @return NONE = 仍在推进（已受理或 BUSY 等待）；否则为应当交付的终态原因
 */
static cantp_reason_t cantp_try_send(uint16_t sdu, cantp_ret_t *fail_code)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    cantp_npdu_request_t request;
    cantp_ret_t ret;
    uint32_t now;
    cantp_next_token++;
    slot->token = cantp_next_token;
    request.instance = slot->ref.instance;
    request.npdu = slot->is_fc ? cantp_cfg->nsdus[sdu].fc_npdu :
        cantp_cfg->nsdus[sdu].data_npdu;
    request.frame_token = slot->token;
    request.data = slot->frame;
    request.len = CANTP_FRAME_LEN;
    ret = cantp_port->npdu_send(cantp_port->user, &request);
    now = cantp_now();
    if (ret == CANTP_RET_OK) {
        if (!slot->is_fc) {
            slot->status.committed += slot->status.built - slot->status.confirmed;
        }
        slot->status.lower_busy = 1U;
        slot->status.lower_quiescent = 0U;
        slot->status.state = slot->is_fc ? CANTP_ST_FC_PENDING : CANTP_ST_PENDING;
        slot->status.deadline_at_ms = slot->attempt_at_ms +
            (slot->is_fc ? cantp_time(sdu)->n_ar_ms : cantp_time(sdu)->n_as_ms);
        slot->status.deadline_valid = 1U;
        /* 受理后已超预算也不能伪造清退。 */
        if (cantp_elapsed(now, slot->started_at_ms,
            (slot->is_fc ? cantp_time(sdu)->fc_ms : cantp_time(sdu)->prepare_ms))) {
            return CANTP_REASON_PREPARE_TIMEOUT;
        }
        if (cantp_elapsed(now, slot->attempt_at_ms,
            (slot->is_fc ? cantp_time(sdu)->n_ar_ms : cantp_time(sdu)->n_as_ms))) {
            return slot->is_fc ? CANTP_REASON_TIMEOUT_AR : CANTP_REASON_TIMEOUT_AS;
        }
        return CANTP_REASON_NONE;
    }
    if (ret == CANTP_RET_BUSY) {
        /* 只有 BUSY 保留已构造帧；Main 检查原准备期限，不重读源、不累计 built。 */
        return CANTP_REASON_NONE;
    }
    slot->lower.code = CANTP_LOWER_FAILED;
    slot->lower.native_code = (int32_t)ret;
    *fail_code = ret;
    cantp_emit(sdu, CANTP_EV_LOWER_FAIL, (uint32_t)ret);
    return CANTP_REASON_LOWER_FAILURE;
}

/** 每段只读取一次，BUSY 保留完整帧；偏移只由成功确认推进。 */
static cantp_ret_t cantp_build_data(uint16_t sdu)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    const cantp_nsdu_cfg_t *n = &cantp_cfg->nsdus[sdu];
    uint8_t pos = n->address_format;
    uint8_t i;
    uint32_t remaining;
    cantp_tx_chunk_t chunk;
    cantp_ret_t ret;
    if (slot->status.confirmed > slot->total) {
        return CANTP_RET_PARAM;
    }
    remaining = slot->total - slot->status.confirmed;
    for (i = 0U; i < CANTP_FRAME_LEN; i++) {
        slot->frame[i] = CANTP_PAD_BYTE;
    }
    if (pos != 0U) {
        slot->frame[0] = n->data_addr_byte;
    }
    if (slot->status.confirmed != 0U) {
        slot->frame[pos] = (uint8_t)(0x20U | slot->sn);
        pos++;
    } else if (slot->total <= cantp_sf_limit(n)) {
        slot->frame[pos] = (uint8_t)slot->total;
        pos++;
    } else if (slot->total <= 4095U) {
        slot->frame[pos] = (uint8_t)(0x10U | (slot->total >> 8U));
        slot->frame[pos + 1U] = (uint8_t)(slot->total & 0xFFU);
        pos = (uint8_t)(pos + 2U);
    } else {
        slot->frame[pos] = 0x10U;
        slot->frame[pos + 1U] = 0U;
        for (i = 0U; i < 4U; i++) {
            slot->frame[pos + 2U + i] =
                (uint8_t)((slot->total >> (24U - (8U * i))) & 0xFFU);
        }
        pos = (uint8_t)(pos + 6U);
    }
    chunk.off = slot->status.confirmed;
    chunk.len = (remaining < (uint32_t)(8U - pos)) ? remaining : (uint32_t)(8U - pos);
    chunk.data = &slot->frame[pos];
    if ((chunk.off > slot->total) || (chunk.len > slot->total - chunk.off)) {
        return CANTP_RET_PARAM;
    }
    ret = cantp_port->sdu_read(cantp_port->user, &slot->ref, &chunk);
    if (ret == CANTP_RET_OK) {
        slot->status.built += chunk.len;
        slot->is_fc = false;
        slot->status.state = CANTP_ST_READY;
    }
    return ret;
}

cantp_ret_t cantp_transmit(cantp_sdu_id_t sdu, uint32_t total)
{
    cantp_ret_t ret = cantp_check(sdu, CANTP_DIR_TX);
    cantp_slot_t *slot;
    cantp_sdu_ref_t ref;
    cantp_reason_t reason;
    cantp_ret_t fail_code = CANTP_RET_OK;
    if (ret != CANTP_RET_OK) {
        return ret;
    }
    slot = &cantp_slots[sdu];
    if (cantp_stopping || (slot->status.state != CANTP_ST_IDLE)) {
        return CANTP_RET_BUSY;
    }
    if (total == 0U) {
        return CANTP_RET_PARAM;
    }
    if (total > cantp_cfg->nsdus[sdu].max_sdu) {
        return CANTP_RET_OVERFLOW;
    }
    ref = slot->ref;
    ref.generation = slot->status.generation + 1U;
    ret = cantp_port->tx_acquire(cantp_port->user, &ref, total);
    if (ret != CANTP_RET_OK) {
        return ret;
    }
    cantp_begin(sdu, total);
    cantp_emit(sdu, CANTP_EV_TX_STARTED, total);
    ret = cantp_build_data(sdu);
    if (ret != CANTP_RET_OK) {
        cantp_finish(sdu, CANTP_REASON_BUFFER_FAILURE, CANTP_CANCEL_EXTERNAL);
        return ret;         /* 已交付终态：不能对调用方声称"已受理" */
    }
    slot->status.deadline_valid = 1U;
    slot->status.deadline_at_ms = slot->started_at_ms + cantp_time(sdu)->prepare_ms;
    if (cantp_elapsed(cantp_now(), slot->started_at_ms, cantp_time(sdu)->prepare_ms)) {
        cantp_finish(sdu, CANTP_REASON_PREPARE_TIMEOUT, CANTP_CANCEL_EXTERNAL);
        return CANTP_RET_NOT_READY;
    }
    slot->attempt_at_ms = cantp_now();
    reason = cantp_try_send(sdu, &fail_code);
    if (reason != CANTP_REASON_NONE) {
        cantp_finish(sdu, reason, CANTP_CANCEL_EXTERNAL);
        return (reason == CANTP_REASON_LOWER_FAILURE) ? fail_code : CANTP_RET_NOT_READY;
    }
    return CANTP_RET_OK;
}

static cantp_ret_t cantp_cancel(uint16_t sdu, cantp_direction_t direction,
                               cantp_cancel_cause_t cause)
{
    cantp_ret_t ret = cantp_check(sdu, direction);
    if (ret != CANTP_RET_OK) {
        return ret;
    }
    if ((cause != CANTP_CANCEL_EXTERNAL) && (cause != CANTP_CANCEL_DISABLED) &&
        (cause != CANTP_CANCEL_SHUTDOWN)) {
        return CANTP_RET_PARAM;
    }
    if (cantp_slots[sdu].status.active == 0U) {
        return CANTP_RET_NO_DATA;
    }
    cantp_finish(sdu, CANTP_REASON_CANCELLED, cause);
    return CANTP_RET_OK;
}

cantp_ret_t cantp_cancel_tx(cantp_sdu_id_t sdu, cantp_cancel_cause_t cause)
{
    return cantp_cancel(sdu, CANTP_DIR_TX, cause);
}

cantp_ret_t cantp_cancel_rx(cantp_sdu_id_t sdu, cantp_cancel_cause_t cause)
{
    return cantp_cancel(sdu, CANTP_DIR_RX, cause);
}

cantp_ret_t cantp_get_status(cantp_sdu_id_t sdu, cantp_direction_t direction,
                             cantp_channel_status_t *status)
{
    cantp_ret_t ret = cantp_check(sdu, direction);
    if (ret != CANTP_RET_OK) {
        return ret;
    }
    if (status == NULL) {
        return CANTP_RET_PARAM;
    }
    *status = cantp_slots[sdu].status;
    return CANTP_RET_OK;
}

cantp_ret_t cantp_shutdown(void)
{
    uint16_t i;
    bool busy = false;
    if (!cantp_initialized) {
        return CANTP_RET_NOT_INIT;
    }
    cantp_stopping = true;
    for (i = 0U; i < cantp_cfg->nsdu_num; i++) {
        cantp_finish(i, CANTP_REASON_CANCELLED, CANTP_CANCEL_SHUTDOWN);
        if (cantp_slots[i].status.lower_busy != 0U) {
            busy = true;
        }
    }
    if (busy) {
        return CANTP_RET_BUSY;
    }
    cantp_initialized = false;
    return CANTP_RET_OK;
}

/** 解码对端 STmin：保留值按 127 ms；微秒值向上量化，另覆盖 q 误差。 */
static uint32_t cantp_stmin(uint16_t sdu, uint8_t code)
{
    uint32_t ms = 127U;
    uint32_t q = cantp_time(sdu)->q_ms;
    if (code <= 0x7FU) {
        ms = code;
    } else if ((code >= 0xF1U) && (code <= 0xF9U)) {
        ms = 1U;
    } else {
        /* 保留编码不按零处理，防止过快发送。 */
    }
    return (ms == 0U) ? 0U : ((((ms + q - 1U) / q) * q) + q);
}

static bool cantp_due(uint32_t now, uint32_t at)
{
    return (uint32_t)(now - at) < CANTP_HALF_PERIOD;
}

static void cantp_wait(uint16_t sdu, cantp_state_t state, uint32_t at, uint32_t span)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    slot->status.state = state;
    slot->status.deadline_valid = 1U;
    slot->status.deadline_at_ms = at + span;
}

/** 只在 WAIT_FC 消费，早到流控需等待数据帧成功确认。 */
static void cantp_consume_fc(uint16_t sdu, const uint8_t *fc, uint32_t at)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    uint8_t fs = (uint8_t)(fc[0] & 0x0FU);
    if (slot->status.state != CANTP_ST_WAIT_FC) {
        cantp_emit(sdu, CANTP_EV_UNEXPECTED_FRAME, 3U);
    } else if (cantp_due(at, slot->status.deadline_at_ms)) {
        cantp_finish(sdu, CANTP_REASON_TIMEOUT_BS, CANTP_CANCEL_EXTERNAL);
    } else if (fs == 0U) {
        slot->peer_bs = fc[1];
        slot->block_left = fc[1];
        slot->stmin_ms = cantp_stmin(sdu, fc[2]);
        slot->waits = 0U;
        slot->eligible_at_ms = slot->cf_seen ?
            slot->last_cf_at_ms + slot->stmin_ms : cantp_now();
        if (cantp_due(cantp_now(), slot->eligible_at_ms)) {
            slot->eligible_at_ms = cantp_now();
        }
        slot->status.state = CANTP_ST_WAIT_STMIN;
        slot->status.deadline_valid = 0U;
    } else if (fs == 1U) {
        slot->waits++;
        if (slot->waits > cantp_cfg->nsdus[sdu].wft_max) {
            cantp_finish(sdu, CANTP_REASON_WAIT_LIMIT, CANTP_CANCEL_EXTERNAL);
        } else {
            cantp_wait(sdu, CANTP_ST_WAIT_FC, at, cantp_time(sdu)->n_bs_ms);
        }
    } else {
        cantp_finish(sdu, (fs == 2U) ? CANTP_REASON_BUFFER_REJECT :
            CANTP_REASON_INVALID_FS, CANTP_CANCEL_EXTERNAL);
    }
}

/** RX 已获整容量；早到 CF 可写入，但必须等 CTS 成功才发布。 */
static void cantp_rx_progress(uint16_t sdu, uint32_t at)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    if (cantp_port->rx_loss_epoch(cantp_port->user, slot->ref.instance) != slot->epoch) {
        cantp_finish(sdu, CANTP_REASON_RX_LOSS, CANTP_CANCEL_EXTERNAL);
    } else if (slot->status.committed == slot->total) {
        cantp_finish(sdu, CANTP_REASON_OK, CANTP_CANCEL_EXTERNAL);
    } else if (slot->block_left == 0U) {
        slot->started_at_ms = at;
        slot->attempt_at_ms = cantp_now();
        cantp_wait(sdu, CANTP_ST_FC_READY, at, cantp_time(sdu)->fc_ms);
    } else {
        cantp_wait(sdu, CANTP_ST_WAIT_CF, at, cantp_time(sdu)->n_cr_ms);
    }
}

static void cantp_data_acked(uint16_t sdu, uint32_t at)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    uint8_t j;
    bool first = (slot->status.confirmed == 0U);
    slot->status.confirmed = slot->status.committed;
    if (first) {
        slot->status.first_frame_acked = 1U;
        slot->status.first_acked_at_ms = at;
    } else {
        slot->sn = (uint8_t)((slot->sn + 1U) & 0x0FU);
        slot->cf_seen = true;
        slot->last_cf_at_ms = at;
        if (slot->peer_bs != 0U) {
            slot->block_left--;
        }
    }
    if (slot->status.confirmed == slot->total) {
        cantp_finish(sdu, CANTP_REASON_OK, CANTP_CANCEL_EXTERNAL);
    } else if (first || ((slot->peer_bs != 0U) && (slot->block_left == 0U))) {
        slot->waits = 0U;
        cantp_wait(sdu, CANTP_ST_WAIT_FC, at, cantp_time(sdu)->n_bs_ms);
        for (j = 0U; j < slot->early_num; j++) {
            if (slot->status.active != 0U) {
                /* 早到事件可先于确认观测，不能用无符号负差误判超时。 */
                uint32_t received_at = cantp_due(slot->early_at_ms[j], at) ?
                    slot->early_at_ms[j] : at;
                cantp_consume_fc(sdu, slot->early_fc[j], received_at);
            }
        }
        slot->early_num = 0U;
    } else {
        slot->eligible_at_ms = at + slot->stmin_ms;
        slot->status.state = CANTP_ST_WAIT_STMIN;
        slot->status.deadline_valid = 0U;
    }
}

void cantp_tx_confirm(const cantp_confirm_event_t *event)
{
    uint16_t i;
    if (!cantp_initialized || (event == NULL) ||
        (event->instance >= cantp_cfg->instance_num) ||
        ((event->result.code != CANTP_LOWER_OK) &&
         (event->result.code != CANTP_LOWER_FAILED) &&
         (event->result.code != CANTP_LOWER_CANCELLED))) {
        return;
    }
    for (i = 0U; i < cantp_cfg->nsdu_num; i++) {
        cantp_slot_t *slot = &cantp_slots[i];
        const cantp_nsdu_cfg_t *n = &cantp_cfg->nsdus[i];
        uint32_t span = slot->is_fc ? cantp_time(i)->n_ar_ms : cantp_time(i)->n_as_ms;
        cantp_reason_t timeout = slot->is_fc ? CANTP_REASON_TIMEOUT_AR :
            CANTP_REASON_TIMEOUT_AS;
        if ((slot->status.lower_busy == 0U) || (slot->ref.instance != event->instance) ||
            ((slot->is_fc ? n->fc_npdu : n->data_npdu) != event->npdu) ||
            (slot->token != event->frame_token)) {
            continue;
        }
        slot->status.lower_busy = 0U;
        slot->status.lower_quiescent = 1U;
        slot->lower = event->result;
        if (slot->status.active == 0U) {
            slot->status.state = CANTP_ST_IDLE;
            slot->status.quarantined = 0U;
            slot->status.deadline_valid = 0U;
        } else if (cantp_elapsed(cantp_now(), slot->attempt_at_ms, span)) {
            cantp_emit(i, CANTP_EV_TIMEOUT, (uint32_t)timeout);
            cantp_finish(i, timeout, CANTP_CANCEL_EXTERNAL);
        } else if (event->result.code != CANTP_LOWER_OK) {
            cantp_emit(i, CANTP_EV_LOWER_FAIL, (uint32_t)event->result.native_code);
            cantp_finish(i, CANTP_REASON_LOWER_FAILURE, CANTP_CANCEL_EXTERNAL);
        } else if (slot->is_fc) {
            cantp_rx_progress(i, slot->cf_seen ? slot->last_cf_at_ms : event->observed_at_ms);
        } else {
            cantp_data_acked(i, event->observed_at_ms);
        }
        break;
    }
}

/** 新 SF 先验证，再替换旧租约；在途 FC 必须先清退，不能复用。 */
static void cantp_receive_sf(uint16_t sdu, const cantp_rx_event_t *event, uint8_t offset)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    uint32_t total = (uint32_t)(event->data[offset] & 0x0FU);
    uint32_t capacity = 0U;
    uint32_t epoch;
    cantp_ret_t ret;
    cantp_sdu_ref_t ref = slot->ref;
    cantp_rx_chunk_t chunk;
    if ((total == 0U) || (total > cantp_cfg->nsdus[sdu].max_sdu) ||
        (total > cantp_sf_limit(&cantp_cfg->nsdus[sdu])) ||
        ((event->len != CANTP_FRAME_LEN) && (event->len != total + offset + 1U))) {
        cantp_emit(sdu, CANTP_EV_UNEXPECTED_FRAME, (uint32_t)CANTP_REASON_INVALID_PDU);
        return;
    }
    epoch = cantp_port->rx_loss_epoch(cantp_port->user, event->instance);
    if (epoch != event->loss_epoch) {
        cantp_emit(sdu, CANTP_EV_LOSS, epoch);
        return;
    }
    cantp_finish(sdu, CANTP_REASON_UNEXPECTED_PDU, CANTP_CANCEL_EXTERNAL);
    if (slot->status.lower_busy != 0U) {
        return;
    }
    ref.generation = slot->status.generation + 1U;
    ret = cantp_port->sdu_reserve(cantp_port->user, &ref, total, &capacity);
    if (ret != CANTP_RET_OK) {
        cantp_emit(sdu, CANTP_EV_UNEXPECTED_FRAME, (uint32_t)CANTP_REASON_BUFFER_REJECT);
        return;
    }
    cantp_begin(sdu, total);
    slot->epoch = epoch;
    slot->status.built = total;
    cantp_emit(sdu, CANTP_EV_RX_STARTED, total);
    if (capacity < total) {
        cantp_finish(sdu, CANTP_REASON_BUFFER_FAILURE, CANTP_CANCEL_EXTERNAL);
        return;
    }
    chunk.off = 0U;
    chunk.len = total;
    chunk.data = &event->data[offset + 1U];
    ret = cantp_port->sdu_write(cantp_port->user, &slot->ref, &chunk);
    if (ret != CANTP_RET_OK) {
        cantp_finish(sdu, CANTP_REASON_BUFFER_FAILURE, CANTP_CANCEL_EXTERNAL);
        return;
    }
    slot->status.committed = total;
    /* 唯一成功发布点前重读，捕捉复制期间新发生的队列丢帧。 */
    epoch = cantp_port->rx_loss_epoch(cantp_port->user, event->instance);
    if (epoch != slot->epoch) {
        cantp_emit(sdu, CANTP_EV_LOSS, epoch);
        cantp_finish(sdu, CANTP_REASON_RX_LOSS, CANTP_CANCEL_EXTERNAL);
    } else if ((uint32_t)(cantp_now() - event->rx_at_ms) > cantp_time(sdu)->r_ms) {
        cantp_emit(sdu, CANTP_EV_BUDGET_OVERRUN, cantp_now() - event->rx_at_ms);
        cantp_finish(sdu, CANTP_REASON_SCHEDULE_OVERRUN, CANTP_CANCEL_EXTERNAL);
    } else {
        cantp_finish(sdu, CANTP_REASON_OK, CANTP_CANCEL_EXTERNAL);
    }
}

/** FC 构造不影响载荷计数；OVFLW 无上层租约但仍保留独占下层占用。 */
static void cantp_send_fc(uint16_t sdu)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    const cantp_nsdu_cfg_t *n = &cantp_cfg->nsdus[sdu];
    uint8_t pos = n->address_format;
    uint8_t i;
    cantp_ret_t fail = CANTP_RET_OK;
    cantp_reason_t reason;
    if ((slot->status.state != CANTP_ST_FC_READY) ||
        (slot->status.lower_busy != 0U)) {
        return;
    }
    for (i = 0U; i < CANTP_FRAME_LEN; i++) {
        slot->frame[i] = CANTP_PAD_BYTE;
    }
    if (pos != 0U) {
        slot->frame[0] = n->fc_addr_byte;
    }
    slot->frame[pos] = (uint8_t)(0x30U | slot->fc_fs);
    slot->frame[pos + 1U] = n->bs;
    slot->frame[pos + 2U] = n->stmin_code;
    slot->is_fc = true;
    slot->block_left = n->bs;
    slot->cf_seen = false;
    reason = cantp_try_send(sdu, &fail);
    if (reason != CANTP_REASON_NONE) {
        cantp_finish(sdu, reason, CANTP_CANCEL_EXTERNAL);
    }
}

static bool cantp_rx_copy(uint16_t sdu, const cantp_rx_event_t *event,
                          uint8_t pos, uint32_t bytes)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    cantp_rx_chunk_t chunk;
    cantp_ret_t ret;
    chunk.off = slot->status.committed;
    chunk.len = bytes;
    chunk.data = &event->data[pos];
    if ((chunk.off > slot->total) || (chunk.len > slot->total - chunk.off)) {
        cantp_finish(sdu, CANTP_REASON_INVALID_PDU, CANTP_CANCEL_EXTERNAL);
        return false;
    }
    slot->status.built += bytes;
    ret = cantp_port->sdu_write(cantp_port->user, &slot->ref, &chunk);
    if (ret != CANTP_RET_OK) {
        cantp_finish(sdu, CANTP_REASON_BUFFER_FAILURE, CANTP_CANCEL_EXTERNAL);
        return false;
    }
    slot->status.committed += bytes;
    if ((event->loss_epoch != slot->epoch) ||
        (cantp_port->rx_loss_epoch(cantp_port->user, event->instance) != slot->epoch)) {
        cantp_finish(sdu, CANTP_REASON_RX_LOSS, CANTP_CANCEL_EXTERNAL);
        return false;
    }
    return true;
}

static void cantp_receive_ff(uint16_t sdu, const cantp_rx_event_t *event, uint8_t pos)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    const cantp_nsdu_cfg_t *n = &cantp_cfg->nsdus[sdu];
    uint32_t total;
    uint32_t capacity = 0U;
    uint8_t i;
    cantp_ret_t ret = CANTP_RET_OVERFLOW;
    cantp_sdu_ref_t ref = slot->ref;
    if ((event->len != CANTP_FRAME_LEN) || (n->ta_type != CANTP_TA_PHYSICAL) ||
        (n->fc_npdu == CANTP_NPDU_NONE)) {
        return;
    }
    total = ((uint32_t)(event->data[pos] & 0x0FU) << 8U) | event->data[pos + 1U];
    pos = (uint8_t)(pos + 2U);
    if (total == 0U) {
        for (i = 0U; i < 4U; i++) {
            total = (total << 8U) | event->data[pos + i];
        }
        pos = (uint8_t)(pos + 4U);
        if (total <= 4095U) {
            return;
        }
    } else if (total <= cantp_sf_limit(n)) {
        return;
    } else {
        /* 合法短 FF。 */
    }
    if (event->loss_epoch != cantp_port->rx_loss_epoch(cantp_port->user, event->instance)) {
        return;
    }
    /* 新 FF 已完整验证；替换旧 RX 时先归还旧租约。下层屏障在分派处处理。 */
    cantp_finish(sdu, CANTP_REASON_UNEXPECTED_PDU, CANTP_CANCEL_EXTERNAL);
    if (slot->status.lower_busy != 0U) {
        return;
    }
    ref.generation = slot->status.generation + 1U;
    if (total <= n->max_sdu) {
        ret = cantp_port->sdu_reserve(cantp_port->user, &ref, total, &capacity);
    }
    if (ret != CANTP_RET_OK) {
        slot->fc_fs = 2U;
        slot->started_at_ms = event->rx_at_ms;
        slot->attempt_at_ms = cantp_now();
        cantp_emit(sdu, CANTP_EV_UNEXPECTED_FRAME, (uint32_t)CANTP_REASON_BUFFER_REJECT);
        cantp_wait(sdu, CANTP_ST_FC_READY, event->rx_at_ms, cantp_time(sdu)->fc_ms);
        cantp_send_fc(sdu);
        return;
    }
    cantp_begin(sdu, total);
    slot->epoch = event->loss_epoch;
    slot->fc_fs = 0U;
    cantp_emit(sdu, CANTP_EV_RX_STARTED, total);
    if (capacity < total) {
        cantp_finish(sdu, CANTP_REASON_BUFFER_FAILURE, CANTP_CANCEL_EXTERNAL);
    } else if (cantp_rx_copy(sdu, event, pos, (uint32_t)(8U - pos))) {
        slot->started_at_ms = event->rx_at_ms;
        slot->attempt_at_ms = cantp_now();
        cantp_wait(sdu, CANTP_ST_FC_READY, event->rx_at_ms, cantp_time(sdu)->fc_ms);
        cantp_send_fc(sdu);
    } else {
        /* copy 已终结租约。 */
    }
}

static void cantp_receive_cf(uint16_t sdu, const cantp_rx_event_t *event, uint8_t pos)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    uint32_t bytes = slot->total - slot->status.committed;
    bool pending = (slot->status.state == CANTP_ST_FC_PENDING);
    if (((slot->status.state != CANTP_ST_WAIT_CF) && !pending) ||
        (slot->status.active == 0U) || (slot->block_left == 0U)) {
        cantp_emit(sdu, CANTP_EV_UNEXPECTED_FRAME, 2U);
        return;
    }
    if ((!pending || slot->cf_seen) && cantp_due(event->rx_at_ms,
        slot->cf_seen ? slot->last_cf_at_ms + cantp_time(sdu)->n_cr_ms :
        slot->status.deadline_at_ms)) {
        cantp_finish(sdu, CANTP_REASON_TIMEOUT_CR, CANTP_CANCEL_EXTERNAL);
        return;
    }
    if ((event->data[pos] & 0x0FU) != slot->sn) {
        cantp_finish(sdu, CANTP_REASON_WRONG_SN, CANTP_CANCEL_EXTERNAL);
        return;
    }
    pos++;
    if (bytes > (uint32_t)(8U - pos)) {
        bytes = (uint32_t)(8U - pos);
    }
    if ((event->len != CANTP_FRAME_LEN) && (event->len != pos + bytes)) {
        cantp_finish(sdu, CANTP_REASON_INVALID_PDU, CANTP_CANCEL_EXTERNAL);
        return;
    }
    if (cantp_rx_copy(sdu, event, pos, bytes)) {
        slot->sn = (uint8_t)((slot->sn + 1U) & 0x0FU);
        slot->block_left--;
        slot->cf_seen = true;
        slot->last_cf_at_ms = event->rx_at_ms;
        if (!pending) {
            cantp_rx_progress(sdu, event->rx_at_ms);
            if (slot->status.state == CANTP_ST_FC_READY) {
                cantp_send_fc(sdu);
            }
        }
    }
}

static void cantp_receive_fc(uint16_t sdu, const cantp_rx_event_t *event, uint8_t pos)
{
    cantp_slot_t *slot = &cantp_slots[sdu];
    uint8_t j;
    if ((event->len != CANTP_FRAME_LEN) && (event->len != pos + 3U)) {
        if (slot->status.active != 0U) {
            cantp_finish(sdu, CANTP_REASON_INVALID_PDU, CANTP_CANCEL_EXTERNAL);
        }
        return;
    }
    if (slot->status.state == CANTP_ST_WAIT_FC) {
        cantp_consume_fc(sdu, &event->data[pos], event->rx_at_ms);
    } else if ((slot->status.state == CANTP_ST_PENDING) &&
        (slot->total > cantp_sf_limit(&cantp_cfg->nsdus[sdu])) &&
        ((slot->status.confirmed == 0U) ||
         ((slot->peer_bs != 0U) && (slot->block_left == 1U)))) {
        if (slot->early_num >= 2U) {
            cantp_finish(sdu, CANTP_REASON_WAIT_LIMIT, CANTP_CANCEL_EXTERNAL);
        } else {
            for (j = 0U; j < 3U; j++) {
                slot->early_fc[slot->early_num][j] = event->data[pos + j];
            }
            slot->early_at_ms[slot->early_num] = event->rx_at_ms;
            slot->early_num++;
        }
    } else {
        cantp_emit(sdu, CANTP_EV_UNEXPECTED_FRAME, 3U);
    }
}

void cantp_rx_npdu(const cantp_rx_event_t *event)
{
    uint16_t i;
    if (!cantp_initialized || cantp_stopping || (event == NULL) ||
        (event->instance >= cantp_cfg->instance_num) || (event->data == NULL) ||
        (event->len == 0U) || (event->len > CANTP_FRAME_LEN)) {
        return;
    }
    for (i = 0U; i < cantp_cfg->nsdu_num; i++) {
        const cantp_nsdu_cfg_t *n = &cantp_cfg->nsdus[i];
        cantp_slot_t *slot = &cantp_slots[i];
        uint8_t pos = n->address_format;
        uint8_t pci;
        bool tx = (n->direction == (uint8_t)CANTP_DIR_TX);
        if ((n->instance != event->instance) || (event->len <= pos)) {
            continue;
        }
        pci = (uint8_t)(event->data[pos] >> 4U);
        if ((tx && ((pci != 3U) || (n->fc_npdu != event->npdu))) ||
            (!tx && ((pci == 3U) || (n->data_npdu != event->npdu))) ||
            ((pos != 0U) && (event->data[0] != (tx ? n->fc_addr_byte : n->data_addr_byte)))) {
            continue;
        }
        if ((slot->status.state == CANTP_ST_DRAIN) ||
            (slot->status.state == CANTP_ST_QUARANTINED)) {
            return;
        }
        if ((uint32_t)(cantp_now() - event->rx_at_ms) > cantp_time(i)->r_ms) {
            cantp_emit(i, CANTP_EV_BUDGET_OVERRUN, cantp_now() - event->rx_at_ms);
            cantp_finish(i, CANTP_REASON_SCHEDULE_OVERRUN, CANTP_CANCEL_EXTERNAL);
        } else if (tx) {
            cantp_receive_fc(i, event, pos);
        } else if (pci == 0U) {
            cantp_receive_sf(i, event, pos);
        } else if (pci == 1U) {
            cantp_receive_ff(i, event, pos);
        } else if (pci == 2U) {
            cantp_receive_cf(i, event, pos);
        } else {
            cantp_emit(i, CANTP_EV_UNEXPECTED_FRAME, pci);
        }
        break;
    }
}

void cantp_lower_rx_loss(cantp_instance_id_t instance, uint32_t loss_epoch)
{
    uint16_t i;
    if (!cantp_initialized || (instance >= cantp_cfg->instance_num)) {
        return;
    }
    cantp_instances[instance].epoch = loss_epoch;
    for (i = 0U; i < cantp_cfg->nsdu_num; i++) {
        cantp_slot_t *slot = &cantp_slots[i];
        if ((slot->ref.instance == instance) && (slot->ref.direction == CANTP_DIR_RX) &&
            (slot->status.active != 0U) && (slot->epoch != loss_epoch)) {
            cantp_emit(i, CANTP_EV_LOSS, loss_epoch);
            cantp_finish(i, CANTP_REASON_RX_LOSS, CANTP_CANCEL_EXTERNAL);
        }
    }
}

void cantp_lower_serviced(cantp_instance_id_t instance, uint32_t observed_at_ms)
{
    if (cantp_initialized && (instance < cantp_cfg->instance_num)) {
        uint32_t interval = observed_at_ms - cantp_instances[instance].serviced_at_ms;
        if (interval > cantp_instances[instance].peak_ms) {
            cantp_instances[instance].peak_ms = interval;
        }
        cantp_instances[instance].serviced_at_ms = observed_at_ms;
    }
}

void cantp_main(void)
{
    uint16_t i;
    uint32_t now;
    cantp_reason_t reason;
    cantp_ret_t fail_code;
    if (!cantp_initialized) {
        return;
    }
    now = cantp_now();
    for (i = 0U; i < cantp_cfg->nsdu_num; i++) {
        cantp_slot_t *slot = &cantp_slots[i];
        const cantp_timing_cfg_t *t = cantp_time(i);
        const cantp_instance_t *inst = &cantp_instances[slot->ref.instance];
        uint32_t gap = now - inst->serviced_at_ms;
        if (inst->peak_ms > gap) {
            gap = inst->peak_ms;
        }
        /* ★ 只对**活动**事务判 H 违约：空闲槽既不刷事件、也不该被"终结"。
         *   否则主循环只要停过一次（断点/烧写），之后每轮每个槽都刷一条超预算事件。 */
        if ((slot->status.active != 0U) && (gap > t->h_ms)) {
            cantp_emit(i, CANTP_EV_BUDGET_OVERRUN, gap);
            cantp_finish(i, CANTP_REASON_SCHEDULE_OVERRUN, CANTP_CANCEL_EXTERNAL);
        }
        if (slot->status.state == CANTP_ST_DRAIN) {
            if ((uint32_t)(now - slot->status.deadline_at_ms) < CANTP_HALF_PERIOD) {
                slot->status.state = CANTP_ST_QUARANTINED;
                slot->status.quarantined = 1U;
                slot->status.deadline_valid = 0U;
                cantp_emit(i, CANTP_EV_QUARANTINED, 0U);
            }
        } else if ((slot->status.state == CANTP_ST_PENDING) ||
                   (slot->status.state == CANTP_ST_FC_PENDING)) {
            uint32_t span = slot->is_fc ? t->n_ar_ms : t->n_as_ms;
            if (cantp_elapsed(now, slot->attempt_at_ms, span)) {
                reason = slot->is_fc ? CANTP_REASON_TIMEOUT_AR : CANTP_REASON_TIMEOUT_AS;
                cantp_emit(i, CANTP_EV_TIMEOUT, (uint32_t)reason);
                cantp_finish(i, reason, CANTP_CANCEL_EXTERNAL);
            }
        } else if ((slot->status.state == CANTP_ST_WAIT_FC) ||
                   (slot->status.state == CANTP_ST_WAIT_CF)) {
            if (cantp_due(now, slot->status.deadline_at_ms)) {
                reason = (slot->status.state == CANTP_ST_WAIT_FC) ?
                    CANTP_REASON_TIMEOUT_BS : CANTP_REASON_TIMEOUT_CR;
                cantp_emit(i, CANTP_EV_TIMEOUT, (uint32_t)reason);
                cantp_finish(i, reason, CANTP_CANCEL_EXTERNAL);
            }
        } else if (slot->status.state == CANTP_ST_FC_READY) {
            if (cantp_due(now, slot->status.deadline_at_ms)) {
                cantp_finish(i, CANTP_REASON_PREPARE_TIMEOUT, CANTP_CANCEL_EXTERNAL);
            } else {
                cantp_send_fc(i);
            }
        } else if (slot->status.state == CANTP_ST_WAIT_STMIN) {
            if (cantp_due(now, slot->eligible_at_ms)) {
                slot->started_at_ms = slot->eligible_at_ms;
                slot->attempt_at_ms = now;
                if (cantp_elapsed(now, slot->started_at_ms, t->prepare_ms)) {
                    cantp_finish(i, CANTP_REASON_PREPARE_TIMEOUT, CANTP_CANCEL_EXTERNAL);
                } else if (cantp_build_data(i) != CANTP_RET_OK) {
                    cantp_finish(i, CANTP_REASON_BUFFER_FAILURE, CANTP_CANCEL_EXTERNAL);
                } else {
                    fail_code = CANTP_RET_OK;
                    reason = cantp_try_send(i, &fail_code);
                    if (reason != CANTP_REASON_NONE) {
                        cantp_finish(i, reason, CANTP_CANCEL_EXTERNAL);
                    }
                }
            }
        } else if (slot->status.state == CANTP_ST_READY) {
            if (cantp_elapsed(now, slot->started_at_ms, t->prepare_ms)) {
                cantp_emit(i, CANTP_EV_TIMEOUT, (uint32_t)CANTP_REASON_PREPARE_TIMEOUT);
                cantp_finish(i, CANTP_REASON_PREPARE_TIMEOUT, CANTP_CANCEL_EXTERNAL);
            } else {
                fail_code = CANTP_RET_OK;
                reason = cantp_try_send(i, &fail_code);
                if (reason != CANTP_REASON_NONE) {
                    cantp_finish(i, reason, CANTP_CANCEL_EXTERNAL);
                }
            }
        } else {
            /* IDLE 与隔离态不主动提交，隔离态只消费原确认。 */
        }
    }
    for (i = 0U; i < cantp_cfg->instance_num; i++) {
        cantp_instances[i].peak_ms = 0U;
    }
}
