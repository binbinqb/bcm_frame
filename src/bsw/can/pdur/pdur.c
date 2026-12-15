/**
 * @file    pdur.c
 * @brief   PduR 实现：IF 路由 + 路由组 + 统计（首版，无 TP/NM）
 *
 * @details 两张静态表（`cfg_pdur.c`）各查一次，O(n) 线性查找 ——
 *          首版共 2 条，按数组下标查表反而更难读；表变大再换索引。
 *
 * @section PDUR_FLOW 收发两条路径
 * @code
 *   CanIf_RxIndication ──(链路 IF)──► LsduR_RxIndication
 *                                          │ 查 cfg_lsdur_lower（归属）
 *                                          ▼ PDUR
 *                                    PduR_RxIndicationFromLower
 *                                          │ 查 cfg_pdur_rx_if（上层 PDU/目的/组）
 *                                          ▼
 *                                    Com/Dcm 的 rx 回调（未注册 → rx_no_upper）
 *
 *   Com/Dcm ──PduR_Transmit──► 查 cfg_pdur_tx_if ──► CanIf_Transmit ──► HAL
 *   CanIf 确认 ──► LsduR_TxConfirmation ──► PduR_TxConfirmationFromLower
 *                                          │ 按**下层 TxPduId**反查上层
 *                                          ▼ Com/Dcm 的 tx 回调
 * @endcode
 *
 * @note    路由组用 32 位位图，但只开放前 `CFG_PDUR_GROUP_NUM` 位；
 *          越界组号一律 `HAL_ERR_PARAM`，不做静默截断。
 * @warning 本文件不 include 任何 OS/驱动头：它是纯数据面，可在主循环上下文调用。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：IF 路由、路由组、收发统计（T09） |
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：① Init 幂等（原每次清空上层注册并重开路由组）；② 补 TX `lower_pdu` 唯一校验（两路共用同一下层 PduId 会导致确认错投第一条）；③ 补表项重叠校验 |
 *
 * @ingroup bsw_pdur
 */

#include <stddef.h>

#include "pdur.h"
#include "lsdur.h"
#include "periph/cfg_pdur.h"

/** @brief 上层回调登记表（下标 = pdur_dest_t） */
typedef struct {
    pdur_rx_indication_t   rx;
    pdur_tx_confirmation_t tx;
} pdur_upper_t;

static pdur_upper_t s_upper[PDUR_DEST_NUM];
static pdur_stats_t s_stats;
static uint8_t      s_inited;

static const cfg_pdur_rx_if_t *s_rx_tab;
static uint8_t                 s_rx_num;
static const cfg_pdur_tx_if_t *s_tx_tab;
static uint8_t                 s_tx_num;

/** @brief 路由组位图（1=开） */
static uint32_t s_groups;

hal_status_t PduR_Init(void)
{
    const cfg_pdur_rx_if_t *rx;
    const cfg_pdur_tx_if_t *tx;
    uint8_t rx_num = 0U;
    uint8_t tx_num = 0U;
    uint8_t i;

    /* 幂等：重复调用必须**什么都不做**。
     * 原实现每次都会清空 s_upper 并把所有路由组重新打开 ——
     * Com 注册后再 Init 一次，Rx 立刻变成 rx_no_upper、在途 Tx 确认丢失回调、
     * 已关闭的路由组被重新打开，而头文件当时写的是"幂等"。 */
    if (s_inited != 0U) {
        return HAL_OK;
    }

    rx = cfg_pdur_rx_if(&rx_num);
    tx = cfg_pdur_tx_if(&tx_num);
    if ((rx == NULL) || (tx == NULL) || (rx_num == 0U)) {
        return HAL_ERR_PARAM;       /* 没有接收路由 = 配置缺失，不是"空表合法" */
    }

    /* 目的模块与组号在 Init 就校验：坏配置不能等到第一帧才发现 */
    for (i = 0U; i < rx_num; i++) {
        if ((rx[i].dest <= PDUR_DEST_NONE) || (rx[i].dest >= PDUR_DEST_NUM) ||
            (rx[i].group >= CFG_PDUR_GROUP_NUM)) {
            return HAL_ERR_PARAM;
        }
    }
    for (i = 0U; i < tx_num; i++) {
        if ((tx[i].dest <= PDUR_DEST_NONE) || (tx[i].dest >= PDUR_DEST_NUM) ||
            (tx[i].group >= CFG_PDUR_GROUP_NUM)) {
            return HAL_ERR_PARAM;
        }
    }

    /* ── 表项重叠校验（O(n²)，只在 Init 跑一次；n 是报文数，几十条）──
     * 路由查表都是"命中第一条就 break"，所以重复项 = 后面那条**永久无效**，
     * 且现象是"这个 PDU 就是不收/不发"，与"根本没配"完全一样。
     * 这种错只有在表变长（49 条报文）时才容易出现，必须在装配期就拦住。 */
    for (i = 0U; i < rx_num; i++) {
        uint8_t j;

        for (j = (uint8_t)(i + 1U); j < rx_num; j++) {
            if (rx[i].lower_pdu == rx[j].lower_pdu) {
                return HAL_ERR_PARAM;   /* 同一 CanIf RxPduId 配了两条路由 */
            }
        }
    }
    for (i = 0U; i < tx_num; i++) {
        uint8_t j;

        for (j = (uint8_t)(i + 1U); j < tx_num; j++) {
            if (tx[i].upper_pdu == tx[j].upper_pdu) {
                return HAL_ERR_PARAM;   /* 同一 I-PDU 两条发送路由：多播未实现，不静默取第一条 */
            }
            /* ★ 同一 CanIf TxPduId 被两条路由共用 ⇒ **确认错投**：
             *   两路都能 Transmit（按 upper_pdu 查表），确认回来只带 lower_pdu，
             *   查表命中第一条 ⇒ 永远是第一条的 dest + upper_pdu 收到确认，
             *   第二条的上层永远等不到确认（或收到别人的）。
             *   这比"重复 upper_pdu"更隐蔽：发送看起来完全正常。 */
            if (tx[i].lower_pdu == tx[j].lower_pdu) {
                return HAL_ERR_PARAM;
            }
        }
    }

    s_rx_tab = rx;
    s_rx_num = rx_num;
    s_tx_tab = tx;
    s_tx_num = tx_num;

    /* 默认全开：台架要"上电即可路由"；关组是显式动作，不是默认状态。
     * 与"默认禁止未知路径"不冲突——未知路径靠表缺项拒绝，不靠关组。 */
    s_groups = (1UL << CFG_PDUR_GROUP_NUM) - 1UL;

    for (i = 0U; i < (uint8_t)PDUR_DEST_NUM; i++) {
        s_upper[i].rx = NULL;
        s_upper[i].tx = NULL;
    }
    s_inited = 1U;
    return HAL_OK;
}

hal_status_t PduR_RegisterUpper(pdur_dest_t dest, pdur_rx_indication_t rx,
                                pdur_tx_confirmation_t tx)
{
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((dest <= PDUR_DEST_NONE) || (dest >= PDUR_DEST_NUM)) {
        return HAL_ERR_PARAM;
    }
    s_upper[dest].rx = rx;
    s_upper[dest].tx = tx;
    return HAL_OK;
}

hal_status_t PduR_SetRoutingGroup(uint8_t group, bool on)
{
    if (group >= CFG_PDUR_GROUP_NUM) {
        return HAL_ERR_PARAM;
    }
    if (on) {
        s_groups |= (1UL << group);
    } else {
        s_groups &= ~(1UL << group);
    }
    return HAL_OK;
}

bool PduR_IsRoutingGroupOn(uint8_t group)
{
    if (group >= CFG_PDUR_GROUP_NUM) {
        return false;
    }
    return ((s_groups & (1UL << group)) != 0UL);
}

hal_status_t PduR_Transmit(pdur_pdu_id_t upper_pdu, const uint8_t *data, uint8_t len)
{
    const cfg_pdur_tx_if_t *c = NULL;
    hal_status_t rc;
    uint8_t i;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    s_stats.tx_requested++;

    for (i = 0U; i < s_tx_num; i++) {
        if (s_tx_tab[i].upper_pdu == upper_pdu) {
            c = &s_tx_tab[i];
            break;
        }
    }
    if (c == NULL) {
        s_stats.tx_rejected_unknown++;
        return HAL_ERR_PARAM;       /* 默认禁止未知路径 */
    }
    if (!PduR_IsRoutingGroupOn(c->group)) {
        s_stats.tx_rejected_group++;
        return HAL_ERR_PARAM;
    }

    rc = CanIf_Transmit((canif_pdu_id_t)c->lower_pdu, data, len);
    if (rc == HAL_OK) {
        s_stats.tx_accepted++;
    } else {
        s_stats.tx_rejected_lower++;   /* 原样返回：调用方要看到 CanIf 的真实原因 */
    }
    return rc;
}

void PduR_RxIndicationFromLower(canif_pdu_id_t lower_pdu, const uint8_t *data, uint8_t len,
                                uint32_t rx_at_ms)
{
    const cfg_pdur_rx_if_t *c = NULL;
    uint8_t i;

    if ((s_inited == 0U) || (data == NULL)) {
        return;
    }

    for (i = 0U; i < s_rx_num; i++) {
        if (s_rx_tab[i].lower_pdu == (uint8_t)lower_pdu) {
            c = &s_rx_tab[i];
            break;
        }
    }
    if (c == NULL) {
        s_stats.rx_unknown_lower++;
        return;
    }
    if (!PduR_IsRoutingGroupOn(c->group)) {
        s_stats.rx_group_off++;
        return;
    }
    if (s_upper[c->dest].rx == NULL) {
        /* 路由成功但上层没来（M2 的 Com 尚未接入）：与"表缺项"分开计 */
        s_stats.rx_no_upper++;
        return;
    }

    s_stats.rx_routed++;
    s_upper[c->dest].rx(c->upper_pdu, data, len, rx_at_ms);
}

void PduR_TxConfirmationFromLower(canif_pdu_id_t lower_pdu, hal_status_t result)
{
    const cfg_pdur_tx_if_t *c = NULL;
    uint8_t i;

    if (s_inited == 0U) {
        return;
    }

    for (i = 0U; i < s_tx_num; i++) {
        if (s_tx_tab[i].lower_pdu == (uint8_t)lower_pdu) {
            c = &s_tx_tab[i];
            break;
        }
    }
    if (c == NULL) {
        s_stats.tx_unknown_conf++;     /* 配置漂移：确认回来了但表里没有 */
        return;
    }

    if (result == HAL_OK) {
        s_stats.tx_confirmed++;
    } else {
        s_stats.tx_failed++;
    }

    /* 目的模块**按表里显式登记的 dest**：收发 I-PDU 号不一定相同
     * （台架表里收是 0x010x、发是 0x020x），按 Rx 表反查会把确认丢掉。
     * 这里不做"猜"，表错了就在 Init 阶段被拒绝。 */
    if (s_upper[c->dest].tx != NULL) {
        s_upper[c->dest].tx(c->upper_pdu, result);
    }
}

void PduR_GetStats(pdur_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_stats;
}
