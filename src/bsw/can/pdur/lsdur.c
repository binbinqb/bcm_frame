/**
 * @file    lsdur.c
 * @brief   LSduR 实现：按下层 PDU 归属把数据/确认分给 PduR / CanTp / CanNm
 *
 * @details 归属表在 `cfg_pdur.c` 的 `s_lsdur[]`。首版只有 PduR 归属；
 *          出现 TP/NM 归属但对应模块尚未初始化时，计 `rx_owner_absent` 并丢弃
 *          —— **不**把它退化成"当普通 I-PDU 送给 PduR"（那是把 N-PDU 当 SDU）。
 *
 * @note  本层不缓冲、不复制、不改长度：Rx 指针只在本次调用内有效。
 * @note  `PduR_*FromLower` 是本层唯一的下游调用点；将来加 CanTp 时同样只在
 *        switch 里加一个 case，不改 CanIf。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：① 归属键加方向（RxPduId 与 TxPduId
 * 是独立编号空间，同值不同对象，原实现只按数值查）；② Tx 归属缺失改用 `tx_conf_owner_absent`（原误用
 * `rx_owner_absent`，污染 Rx 口径）；③ Init 校验 (lower_pdu, dir) 唯一 | | V1.2.0 | 2026-11-03 | binbina |
 * 登记唯一 NM 接收与确认端口，并按 LSduR 归属路由 |
 *
 * @ingroup bsw_pdur
 */

#include "lsdur.h"
#include <stddef.h>

#include "pdur.h"
#include "periph/cfg_pdur.h"

static const cfg_lsdur_lower_t *s_tab;
static uint8_t s_num;
static lsdur_stats_t s_stats;
static uint8_t s_inited;

static canif_rx_link_cb_t nm_rx;    /**< NM 接收端口。 */
static canif_tx_confirm_cb_t nm_tx; /**< NM 确认端口。 */
hal_status_t LsduR_RegisterNm(canif_rx_link_cb_t rx, canif_tx_confirm_cb_t tx)
{
    if ((rx == NULL) || (tx == NULL) || (s_inited == 0U)) {
        return HAL_ERR_PARAM;
    }
    if (((nm_rx != NULL) && (nm_rx != rx)) || ((nm_tx != NULL) && (nm_tx != tx))) {
        return HAL_ERR_BUSY;
    }
    nm_rx = rx;
    nm_tx = tx;
    return HAL_OK;
}

hal_status_t LsduR_Init(void)
{
    const cfg_lsdur_lower_t *tab;
    uint8_t num = 0U;
    uint8_t i;

    if (s_inited != 0U) {
        return HAL_OK; /* 幂等：重复调用不做任何事 */
    }
    tab = cfg_lsdur_lower(&num);
    if ((tab == NULL) || (num == 0U)) {
        return HAL_ERR_PARAM;
    }

    /* (lower_pdu, dir) 必须唯一：查表命中第一条就返回，重复项的后一条永久无效。
     * 这种错在表变长（TP/NM 接入）时最容易出现，且现象等同"没配"。 */
    for (i = 0U; i < num; i++) {
        uint8_t j;

        for (j = (uint8_t)(i + 1U); j < num; j++) {
            if ((tab[i].lower_pdu == tab[j].lower_pdu) && (tab[i].dir == tab[j].dir)) {
                return HAL_ERR_PARAM;
            }
        }
    }

    s_tab = tab;
    s_num = num;
    s_inited = 1U;
    return HAL_OK;
}

/**
 * @brief 查一条下层 PDU 的归属（按 (PduId, 方向) 二元组）
 * @param[in]  lower_pdu 下层 PduId（Rx 或 Tx，含义由 @p dir 决定）
 * @param[in]  dir       方向
 * @param[out] owner     查到时写入归属
 * @return true=查到；false=表里没有
 */
static bool lsdur_owner_of(uint8_t lower_pdu, lsdur_dir_t dir, lsdur_owner_t *owner)
{
    uint8_t i;

    for (i = 0U; i < s_num; i++) {
        if ((s_tab[i].lower_pdu == lower_pdu) && (s_tab[i].dir == dir)) {
            *owner = s_tab[i].owner;
            return true;
        }
    }
    return false;
}

bool LsduR_IsNmRoute(canif_pdu_id_t lower_pdu, lsdur_dir_t dir)
{
    lsdur_owner_t owner = LSDUR_OWNER_NONE;
    return lsdur_owner_of(lower_pdu, dir, &owner) && (owner == LSDUR_OWNER_CANNM);
}

void LsduR_RxIndication(canif_pdu_id_t rx_pdu_id, const uint8_t *data, uint8_t len, uint32_t rx_at_ms)
{
    lsdur_owner_t owner = LSDUR_OWNER_NONE;

    if ((s_inited == 0U) || (data == NULL)) {
        return;
    }
    if (!lsdur_owner_of((uint8_t)rx_pdu_id, LSDUR_DIR_RX, &owner)) {
        s_stats.rx_unknown_lower++;
        return;
    }

    switch (owner) {
    case LSDUR_OWNER_PDUR:
        s_stats.rx_routed++;
        PduR_RxIndicationFromLower(rx_pdu_id, data, len, rx_at_ms);
        break;
    case LSDUR_OWNER_CANNM:
        if (nm_rx != NULL) {
            nm_rx(rx_pdu_id, data, len, rx_at_ms);
            s_stats.rx_routed++;
        } else {
            s_stats.rx_owner_absent++;
        }
        break;
    case LSDUR_OWNER_CANTP:
        /* 归属模块尚未接入：显式计数，不猜、不降级成普通 PDU */
        s_stats.rx_owner_absent++;
        break;
    default:
        s_stats.rx_unknown_lower++;
        break;
    }
}

void LsduR_TxConfirmation(canif_pdu_id_t tx_pdu_id, hal_status_t result)
{
    lsdur_owner_t owner = LSDUR_OWNER_NONE;

    if (s_inited == 0U) {
        return;
    }
    if (!lsdur_owner_of((uint8_t)tx_pdu_id, LSDUR_DIR_TX, &owner)) {
        s_stats.tx_conf_unknown++;
        return;
    }
    if (owner == LSDUR_OWNER_PDUR) {
        s_stats.tx_conf_routed++;
        PduR_TxConfirmationFromLower(tx_pdu_id, result);
    } else if ((owner == LSDUR_OWNER_CANNM) && (nm_tx != NULL)) {
        nm_tx(tx_pdu_id, result);
        s_stats.tx_conf_routed++;
    } else {
        /* 与 Rx **分开**计数：混进 rx_owner_absent 会让"发送确认的归属缺失"
         * 看起来像"接收帧的归属缺失"，排查方向直接跑偏。 */
        s_stats.tx_conf_owner_absent++;
    }
}

void LsduR_GetStats(lsdur_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_stats;
}
