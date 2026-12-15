/**
 * @file    com.c
 * @brief   Com runtime 首版：周期/事件发送 + 接收超时监督 + I-PDU 组
 *
 * @details 调度与超时的判定都在 @ref Com_MainFunction 里，**不使用任何延迟/睡眠**：
 *          每一次推进只看"现在到点了吗"，因此调用节奏从 1 ms 变成 10 ms 也不会
 *          产生累计漂移（详见 `com.h` 的 COM_TIME 一节）。
 *
 * @section COM_ALGO 周期发送：绝对时刻 + 落后跳过
 * @code
 *   if (now < next)            → 没到点
 *   if (now - next > cycle)    → 落后不止一个周期：tx_late += 跳过圈数，
 *                                next = now + cycle（**不补发**）
 *   else                       → next += cycle，发一帧
 * @endcode
 * 用 `(uint32_t)(now - deadline) < 0x80000000` 判"已到点"，32 位回绕安全，
 * 不依赖有符号转换（MISRA 友好）。
 *
 * @section COM_WHY_NOT_SIGNAL 为什么首版不碰信号
 * 信号打包/解包、工程量换算、信号组原子发布属于 T12 Binding；本层只搬 PDU。
 * 在本层塞 codec 会让"超时质量"和"信号编解码"两件事的失败混在一起。
 *
 * @warning 单上下文唯一所有者：裸机放 `board_task_poll`，RTOS 放**一个**任务；
 *          多任务并发调用会把同一份定时器状态改坏。
 *
 * @author  binbina
 * @version V1.3.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：① Com_GetRx 校验输出缓冲长度；② 提交失败与总线失败分开计数（原 tx_failed 混两种语义），并补 tx_confirmed；③ 长度不符计入 rx_bad_len，不再静默丢 |
 * | V1.2.0 | 2026-10-29 | binbina | 新增 `Com_GetRxSnapshot` 与每 PDU 的 `seq`（T12 评审 P0-3）：接收历史由 Com 唯一持有，读者不再靠 `last_ms`/`state` 猜"是否收到过"；调度与超时逻辑不变 |
 * | V1.3.0 | 2026-11-01 | binbina | 修首发最小间隔（U2 评审 A3）：执行侧补 `sent_once` 门控，与 `Com_RequestTx` 同口径——原来上电 < `min_interval` 时首次事件请求会被再挡一次，表现为"首发无缘无故晚一个间隔" |
 *
 * @ingroup bsw_com
 */

#include <stddef.h>

#include "com.h"
#include "com_port.h"
#include "pdur.h"
#include "periph/cfg_com.h"

/** @brief 表容量上限（配置超了在 Init 拒绝，不静默截断） */
#define COM_MAX_TX  (8U)
#define COM_MAX_RX  (8U)

/** @brief 判"已到点"：无符号差值小于半个量程（32 位回绕安全） */
#define COM_REACHED(now, deadline)  (((uint32_t)((now) - (deadline))) < 0x80000000UL)

typedef struct {
    const cfg_com_tx_t *cfg;
    uint8_t  buf[8];
    uint8_t  len;
    uint8_t  has_data;
    uint8_t  pending;
    uint8_t  sent_once;     /**< 曾经成功发过（最小间隔只在此后生效） */
    uint16_t bus_fail;      /**< 本 PDU 的确认失败次数（饱和；全局计数分不出"谁"） */
    uint32_t next_ms;
    uint32_t last_ms;
} com_tx_t;

typedef struct {
    const cfg_com_rx_t *cfg;
    uint8_t       buf[8];
    uint8_t       len;
    uint8_t       seen;      /**< 曾收到过有效帧（接收历史，不随超时清零） */
    com_rx_state_t state;
    uint32_t      last_ms;
    uint32_t      seq;       /**< 有效接收计数（识别"同一版"载荷） */
} com_rx_t;

static com_tx_t s_tx[COM_MAX_TX];
static com_rx_t s_rx[COM_MAX_RX];
static uint8_t  s_tx_num;
static uint8_t  s_rx_num;
static uint32_t s_start_ms;
static uint32_t s_tx_groups;    /**< 位图：1=开 */
static uint32_t s_rx_groups;
static com_stats_t s_stats;
static uint8_t  s_inited;

static bool group_on(uint32_t mask, uint8_t group)
{
    return ((mask & (1UL << group)) != 0UL);
}

hal_status_t Com_Init(void)
{
    const cfg_com_tx_t *tx;
    const cfg_com_rx_t *rx;
    uint8_t tx_num = 0U;
    uint8_t rx_num = 0U;
    uint8_t i;

    tx = cfg_com_tx(&tx_num);
    rx = cfg_com_rx(&rx_num);
    if ((tx == NULL) || (rx == NULL) || (tx_num > COM_MAX_TX) || (rx_num > COM_MAX_RX)) {
        return HAL_ERR_PARAM;
    }

    for (i = 0U; i < tx_num; i++) {
        uint8_t j;

        if ((tx[i].group >= CFG_COM_GROUP_NUM) || (tx[i].dlc == 0U) || (tx[i].dlc > 8U)) {
            return HAL_ERR_PARAM;
        }
        /* 同一 I-PDU 配两条：两个调度状态各自计时 → **同一帧被发两次**。
         * 查表/查状态都按 pdu 命中第一条，第二条的状态永远不被观察。 */
        for (j = (uint8_t)(i + 1U); j < tx_num; j++) {
            if (tx[i].pdu == tx[j].pdu) {
                return HAL_ERR_PARAM;
            }
        }
        s_tx[i].cfg      = &tx[i];
        s_tx[i].len      = tx[i].dlc;
        s_tx[i].has_data  = 0U;
        s_tx[i].pending   = 0U;
        s_tx[i].sent_once = 0U;
        s_tx[i].last_ms  = 0U;
        s_tx[i].next_ms  = Com_Port_NowMs();    /* 周期 PDU 首帧立即到期 */
    }
    for (i = 0U; i < rx_num; i++) {
        uint8_t j;

        if ((rx[i].group >= CFG_COM_GROUP_NUM) || (rx[i].dlc == 0U) || (rx[i].dlc > 8U)) {
            return HAL_ERR_PARAM;
        }
        /* 同一 I-PDU 配两条：RxIndication 命中第一条就 return → 第二条永不更新 */
        for (j = (uint8_t)(i + 1U); j < rx_num; j++) {
            if (rx[i].pdu == rx[j].pdu) {
                return HAL_ERR_PARAM;
            }
        }
        s_rx[i].cfg      = &rx[i];
        s_rx[i].len      = rx[i].dlc;
        s_rx[i].seen     = 0U;
        s_rx[i].state    = COM_RX_WAITING_FIRST;
        s_rx[i].last_ms  = 0U;
        s_rx[i].seq      = 0U;
    }

    s_tx_num  = tx_num;
    s_rx_num  = rx_num;
    s_start_ms = Com_Port_NowMs();
    s_tx_groups = (1UL << CFG_COM_GROUP_NUM) - 1UL;
    s_rx_groups = (1UL << CFG_COM_GROUP_NUM) - 1UL;
    s_inited = 1U;
    return HAL_OK;
}

hal_status_t Com_UpdateTx(uint8_t tx_idx, const uint8_t *data, uint8_t len)
{
    uint8_t i;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((tx_idx >= s_tx_num) || (data == NULL) || (len != s_tx[tx_idx].len)) {
        return HAL_ERR_PARAM;
    }
    for (i = 0U; i < len; i++) {
        s_tx[tx_idx].buf[i] = data[i];
    }
    s_tx[tx_idx].has_data = 1U;
    return HAL_OK;
}

hal_status_t Com_RequestTx(uint8_t tx_idx)
{
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (tx_idx >= s_tx_num) {
        return HAL_ERR_PARAM;
    }
    if (!group_on(s_tx_groups, s_tx[tx_idx].cfg->group)) {
        return HAL_ERR_PARAM;
    }
    /* 周期 PDU 不支持"提前触发"：它的发送由 Com_MainFunction 按节拍驱动。
     * 原实现照样置 pending=1，但周期分支**从不读 pending** ⇒ 首次调用返回 OK
     * 却不生效，之后每次都被下面的 pending 判重拒绝，永久悬挂。
     * 真要"状态变化立即上报"，应把该 PDU 配成事件型（cycle_ms = 0）。 */
    if (s_tx[tx_idx].cfg->cycle_ms != 0U) {
        s_stats.tx_request_on_periodic++;
        return HAL_ERR_PARAM;
    }
    if (s_tx[tx_idx].pending != 0U) {
        /* 已有一个待发请求：**合并**而不是排队（事件报文的语义是最新状态） */
        s_stats.tx_event_dropped++;
        return HAL_ERR_PARAM;
    }
    /* 最小间隔只约束"两次发送之间"。**从未发过时不检查** ——
     * 否则上电后 now < min_interval 的那段时间里，第一次事件请求就被
     * 虚构的"上次发送时刻 0"丢掉（last_ms 初值就是 0）。 */
    if ((s_tx[tx_idx].cfg->min_interval_ms != 0U) && (s_tx[tx_idx].sent_once != 0U)) {
        uint32_t now = Com_Port_NowMs();

        if ((now - s_tx[tx_idx].last_ms) < (uint32_t)s_tx[tx_idx].cfg->min_interval_ms) {
            s_stats.tx_event_dropped++;     /* 最小间隔未到：丢弃本次触发 */
            return HAL_ERR_PARAM;
        }
    }
    s_tx[tx_idx].pending = 1U;
    return HAL_OK;
}

static void com_send(uint8_t tx_idx, uint32_t now)
{
    com_tx_t *t = &s_tx[tx_idx];
    hal_status_t rc;

    /* 没有载荷就不发：发全 0 会让上层以为"这就是最新值"（比不发更危险）。
     * 计数而非静默：T12 接上打包之前，周期 PDU 会一直停在这里。 */
    if (t->has_data == 0U) {
        s_stats.tx_no_data++;
        return;
    }
    rc = PduR_Transmit((pdur_pdu_id_t)t->cfg->pdu, t->buf, t->len);
    if (rc == HAL_OK) {
        s_stats.tx_sent++;
        t->last_ms = now;
        t->sent_once = 1U;
    } else {
        /* 提交阶段就失败（PduR 表缺项/组关，或 CanIf 当场返错）：
         * 与"受理后确认失败"分开计 —— 后者走 Com_TxConfirmation。 */
        s_stats.tx_submit_failed++;
    }
}

void Com_MainFunction(void)
{
    uint32_t now;
    uint32_t elapsed;
    uint8_t i;

    if (s_inited == 0U) {
        return;
    }
    now = Com_Port_NowMs();

    /* ── 发送 ── */
    for (i = 0U; i < s_tx_num; i++) {
        com_tx_t *t = &s_tx[i];
        bool on = group_on(s_tx_groups, t->cfg->group);

        if (t->cfg->cycle_ms != 0U) {
            if (!COM_REACHED(now, t->next_ms)) {
                continue;
            }
            if (!on) {
                /* 组关闭：按周期推进基准，避免重新打开时补发一串 */
                t->next_ms = now + (uint32_t)t->cfg->cycle_ms;
                s_stats.tx_group_off++;
                continue;
            }
            elapsed = now - t->next_ms;
            if (elapsed >= (uint32_t)t->cfg->cycle_ms) {
                /* 落后超过一个周期：跳过，不补发（补发会在总线恢复时制造突发） */
                s_stats.tx_late += (elapsed / (uint32_t)t->cfg->cycle_ms);
                t->next_ms = now + (uint32_t)t->cfg->cycle_ms;
            } else {
                t->next_ms += (uint32_t)t->cfg->cycle_ms;
            }
            com_send(i, now);
        } else {
            /* 事件型：等最小间隔满足后发一次 */
            if (t->pending == 0U) {
                continue;
            }
            if (!on) {
                t->pending = 0U;
                s_stats.tx_group_off++;
                continue;
            }
            /* 与请求侧同一口径：`sent_once` 之前不检查最小间隔。执行侧漏这一条时，
             * 上电后 now < min_interval 的首次事件请求会在**这里**被再挡一次，
             * 请求侧放行、执行侧扣住，表现为"首发无缘无故晚 min_interval"。 */
            if ((t->cfg->min_interval_ms != 0U) && (t->sent_once != 0U)) {
                if ((now - t->last_ms) < (uint32_t)t->cfg->min_interval_ms) {
                    continue;       /* 还不够间隔：保持 pending，不丢 */
                }
            }
            t->pending = 0U;
            com_send(i, now);
        }
    }

    /* ── 接收超时 ── */
    for (i = 0U; i < s_rx_num; i++) {
        com_rx_t *r = &s_rx[i];

        if (r->state == COM_RX_TIMEOUT) {
            continue;               /* 已判超时：等新帧恢复，不重复计数 */
        }
        if (r->cfg->timeout_first_ms == 0U && r->cfg->timeout_after_ms == 0U) {
            continue;               /* 本 PDU 不监督 */
        }
        if (r->seen == 0U) {
            if ((r->cfg->timeout_first_ms != 0U) &&
                ((now - s_start_ms) >= (uint32_t)r->cfg->timeout_first_ms)) {
                r->state = COM_RX_TIMEOUT;
                s_stats.rx_timeout_first++;
            }
        } else {
            if ((r->cfg->timeout_after_ms != 0U) &&
                ((now - r->last_ms) >= (uint32_t)r->cfg->timeout_after_ms)) {
                r->state = COM_RX_TIMEOUT;
                s_stats.rx_timeout_after++;
            }
        }
    }
}

void Com_RxIndication(uint16_t upper_pdu, const uint8_t *data, uint8_t len,
                      uint32_t rx_at_ms)
{
    uint8_t i;

    if ((s_inited == 0U) || (data == NULL)) {
        return;
    }
    for (i = 0U; i < s_rx_num; i++) {
        com_rx_t *r = &s_rx[i];

        if (r->cfg->pdu != upper_pdu) {
            continue;
        }
        if (!group_on(s_rx_groups, r->cfg->group)) {
            s_stats.rx_group_off++;
            return;
        }
        if (len != r->len) {
            /* 长度不符：不更新载荷（避免用半帧覆盖好数据），也不计收到。
             * 但必须计数 —— 否则现象跟"根本没收到"一模一样，无从区分。 */
            s_stats.rx_bad_len++;
            return;
        }
        {
            uint8_t k;
            for (k = 0U; k < len; k++) {
                r->buf[k] = data[k];
            }
        }
        if (r->state == COM_RX_TIMEOUT) {
            s_stats.rx_recovered++;
        }
        r->seen = 1U;
        r->seq++;
        r->state = COM_RX_OK;
        r->last_ms = rx_at_ms;      /* 用 ISR 观测时刻，不用回调执行时刻 */
        s_stats.rx_count++;
        return;
    }
    s_stats.rx_unknown++;
}

void Com_TxConfirmation(uint16_t upper_pdu, hal_status_t result)
{
    if (s_inited == 0U) {
        return;
    }
    if (result == HAL_OK) {
        /* 真正上总线且有 ACK —— 只有这里能证明"发出去了"。
         * tx_sent 只代表 PduR 受理，两者不可互相替代。 */
        s_stats.tx_confirmed++;
    } else {
        /* 总线级失败（20 ms 超时/取消/Bus-Off）：只计数，不自动重试 ——
         * 周期帧由下一周期覆盖；事件帧本就该由上层决定要不要重发。 */
        s_stats.tx_bus_failed++;
        /* ★ 同时记到具体 PDU（饱和，不溢出）：只有全局计数时，周期帧会一直重发、
         *   计数一直涨，但"到底是哪一帧在失败"无从得知。定位见 Com_GetWorstTx。 */
        {
            uint8_t i;
            for (i = 0U; i < s_tx_num; i++) {
                if (s_tx[i].cfg->pdu == upper_pdu) {
                    if (s_tx[i].bus_fail != 0xFFFFU) {
                        s_tx[i].bus_fail++;
                    }
                    break;
                }
            }
        }
    }
}

hal_status_t Com_GetRx(uint8_t rx_idx, com_rx_state_t *state, uint8_t *data,
                       uint8_t max, uint32_t *last_ms)
{
    uint8_t i;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (rx_idx >= s_rx_num) {
        return HAL_ERR_PARAM;
    }
    /* 缓冲不足直接拒绝：**先校验再写**，避免半拷贝后才发现不够 */
    if ((data != NULL) && (max < s_rx[rx_idx].len)) {
        return HAL_ERR_PARAM;
    }
    if (state != NULL) {
        *state = s_rx[rx_idx].state;
    }
    if (last_ms != NULL) {
        *last_ms = s_rx[rx_idx].last_ms;
    }
    if (data != NULL) {
        for (i = 0U; i < s_rx[rx_idx].len; i++) {
            data[i] = s_rx[rx_idx].buf[i];
        }
    }
    return HAL_OK;
}

hal_status_t Com_GetRxSnapshot(uint8_t rx_idx, com_rx_snapshot_t *out)
{
    uint8_t i;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((rx_idx >= s_rx_num) || (out == NULL)) {
        return HAL_ERR_PARAM;
    }
    /* 一次调用内取全：状态、历史、时刻、序号、载荷必须同属一版。
     * 分多次调用（先问状态再拷载荷）中间可能插入一帧，读者会拿到
     * "新状态 + 旧载荷"的错配组合。 */
    out->state = s_rx[rx_idx].state;
    out->ever_received = (s_rx[rx_idx].seen != 0U);
    out->last_ms = s_rx[rx_idx].last_ms;
    out->seq = s_rx[rx_idx].seq;
    out->len = s_rx[rx_idx].len;
    for (i = 0U; i < s_rx[rx_idx].len; i++) {
        out->data[i] = s_rx[rx_idx].buf[i];
    }
    return HAL_OK;
}

hal_status_t Com_SetPduGroup(uint8_t group, bool tx_on, bool rx_on)
{
    if (group >= CFG_COM_GROUP_NUM) {
        return HAL_ERR_PARAM;
    }
    if (tx_on) {
        s_tx_groups |= (1UL << group);
    } else {
        s_tx_groups &= ~(1UL << group);
    }
    if (rx_on) {
        s_rx_groups |= (1UL << group);
    } else {
        s_rx_groups &= ~(1UL << group);
    }
    return HAL_OK;
}

void Com_GetStats(com_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_stats;
}

hal_status_t Com_GetWorstTx(uint8_t *idx, uint16_t *fail_count)
{
    uint8_t i;
    uint8_t best = 0xFFU;
    uint16_t most = 0U;
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((idx == NULL) || (fail_count == NULL)) {
        return HAL_ERR_PARAM;
    }
    for (i = 0U; i < s_tx_num; i++) {
        if (s_tx[i].bus_fail > most) {
            most = s_tx[i].bus_fail;
            best = i;
        }
    }
    *idx = best;            /* 全 0 时 0xFF：没有任何确认失败 */
    *fail_count = most;
    return HAL_OK;
}
