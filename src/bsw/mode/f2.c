/**
 * @file f2.c
 * @brief 组合真实 Com、CanIf、LSduR 和模式模块
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#include "f2.h"
#include "com.h"
#include "canif.h"
#include "lsdur.h"
#include "periph/cfg_com.h"
static uint8_t groups[MODE_NET_COUNT]; /**< 两网不能写同一个组。 */
static uint8_t tx_pdus[MODE_NET_COUNT]; /**< 依据路由确定发送网络。 */
static uint32_t rx_errors, tx_errors; /**< 被 NM 拒绝的通知数。 */
static bool initialized; /**< 装配结果。 */
static Mode_Result send_pdu(uint8_t pdu, const uint8_t data[8])
{
    uint8_t net;
    hal_status_t rc;
    const ComM_Status *comm;

    for (net = 0U; net < MODE_NET_COUNT; net++) {
        if (tx_pdus[net] == pdu) {
            break;
        }
    }
    /* 循环走完仍未命中 ⇒ 该 PDU 不属于任何网络的 NM 发送通道。
     * 必须显式判断：`ComM_GetStatus` 虽然也有边界保护，但把"网号越界"和
     * "配置未初始化"混成同一个 NULL，排障时分不清是配错还是没 Init。 */
    if (net >= MODE_NET_COUNT) {
        return MODE_INVALID;
    }
    comm = ComM_GetStatus(net);
    if (comm == NULL) {
        return MODE_INVALID;
    }
    if (comm->actual != MODE_FULL || comm->pending || comm->result != MODE_OK) {
        return MODE_BUSY;
    }
    rc = CanIf_Transmit(pdu, data, 8U);
    if (rc == HAL_ERR_CAN_TX_FULL) {
        return MODE_BUSY;
    }
    return rc == HAL_OK ? MODE_OK : MODE_FAILED;
}
static Mode_Result set_group(uint8_t net, bool tx, bool rx)
{
    return Com_SetPduGroup(groups[net], tx, rx) == HAL_OK ? MODE_OK : MODE_FAILED;
}
static void nm_rx(canif_pdu_id_t id, const uint8_t *data, uint8_t len, uint32_t now_ms)
{
    if (!initialized || Nm_Receive(id, data, len, now_ms) != MODE_OK) {
        ++rx_errors;
    }
}
static void nm_tx(canif_pdu_id_t id, hal_status_t result)
{
    if (!initialized || Nm_TxConfirmation(id, result == HAL_OK ? MODE_OK : MODE_FAILED) != MODE_OK) {
        ++tx_errors;
    }
}
uint32_t F2_RouteErrors(void)
{
    return rx_errors + tx_errors;
}
Mode_Result F2_Init(const F2_Config *cfg)
{
    uint8_t i;
    BswM_Ports actions;
    if (initialized || cfg == NULL || cfg->group[0] == cfg->group[1] || !cfg->permit) {
        return MODE_INVALID;
    }
    for (i = 0; i < MODE_NET_COUNT; i++) {
        if (cfg->group[i] >= CFG_COM_GROUP_NUM || CanTrcv_Init(i, &cfg->trcv[i]) != MODE_OK) {
            return MODE_INVALID;
        }
        if (!LsduR_IsNmRoute(cfg->nm[i].rx_pdu, LSDUR_DIR_RX) ||
            !LsduR_IsNmRoute(cfg->nm[i].tx_pdu, LSDUR_DIR_TX)) {
            return MODE_INVALID;
        }
        groups[i] = cfg->group[i];
        tx_pdus[i] = cfg->nm[i].tx_pdu;
    }
    actions.group = set_group;
    actions.permit = cfg->permit;
    if (ComM_Init(cfg->request_mode, cfg->confirm_ms) != MODE_OK ||
        Nm_Init(cfg->nm, send_pdu) != MODE_OK ||
        EcuM_Init(&cfg->power, cfg->prepare_ms, cfg->validate_ms) != MODE_OK ||
        BswM_Init(&actions) != MODE_OK) {
        return MODE_INVALID;
    }
    if (LsduR_RegisterNm(nm_rx, nm_tx) != HAL_OK ||
        CanIf_RegisterRxLink(CANIF_LINK_NM, LsduR_RxIndication) != HAL_OK ||
        CanIf_RegisterTxConfirm(CANIF_LINK_NM, LsduR_TxConfirmation) != HAL_OK) {
        return MODE_FAILED;
    }
    /* Com 初始默认开放，必须在启动 CAN 和第一次调度之前关闭两网普通通信。 */
    for (i = 0U; i < MODE_NET_COUNT; i++) {
        if (set_group(i, false, false) != MODE_OK) {
            return MODE_FAILED;
        }
    }
    initialized = true;
    return MODE_OK;
}
Mode_Result F2_Run(uint32_t now_ms, const BswM_Input *in)
{
    return initialized ? BswM_MainFunction(now_ms, in) : MODE_INVALID;
}
