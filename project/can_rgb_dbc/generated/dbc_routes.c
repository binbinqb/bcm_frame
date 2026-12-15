/**
 * @file dbc_routes.c
 * @brief 自动生成的 DbcComm 路由，请修改 DBC、网络配置或模板。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 生成消息表与类型化业务接口 |
 * | V1.1.0 | 2026-12-15 | Codex | 按独立矩阵生成通道配置、周期调度及超时替代值 |
 */
#include "dbc_routes.h"
#include "dbc_comm.h"
#include "hal_can.h"
#include "hal_systick.h"
#include <string.h>

static DbcCommType dbc;
static hal_status_t submission;
static bool pending[1];
static uint32_t last_tx[1];
static uint32_t last_rx[1];
static volatile uint32_t submit_errors;

static void apply_can1_buttons_cmd(bool expired)
{
    static const struct can1_buttons_cmd_t initial = { .btn1 = 0, .btn2 = 0, .btn3 = 0 };
    static const struct can1_buttons_cmd_t replacement = { .btn1 = 0, .btn2 = 0, .btn3 = 0 };

    on_can1_buttons_cmd(expired ? &replacement : &initial);
}

static void unpack_can1_buttons_cmd(DbcCommType *obj, const DbcComm_CanMsgType *msg)
{
    struct can1_buttons_cmd_t signals;
    (void)obj;
    if ((msg->extended == CAN1_BUTTONS_CMD_IS_EXTENDED) && (msg->length == CAN1_BUTTONS_CMD_LENGTH) &&
        (can1_buttons_cmd_unpack(&signals, msg->data, msg->length) == 0)) {
        on_can1_buttons_cmd(&signals);
    }
}

static void pack_can0_led_status(DbcCommType *obj, DbcComm_CanMsgType *msg)
{
    struct can0_led_status_t signals = { .red = 0, .green = 0, .blue = 0 };
    (void)obj;
    fill_can0_led_status(&signals);
    msg->id = CAN0_LED_STATUS_FRAME_ID;
    msg->extended = CAN0_LED_STATUS_IS_EXTENDED;
    msg->length = 0U;
    if (can0_led_status_pack(msg->data, &signals, sizeof(msg->data)) == (int)CAN0_LED_STATUS_LENGTH) {
        msg->length = CAN0_LED_STATUS_LENGTH;
    }
}

void request_can0_led_status(void)
{
    if (CAN0_LED_STATUS_EVENT != 0U) {
        pending[0] = true;
    }
}

static const DbcComm_RxMsgInfoType rx_info[] = {
    { .node = DBCCOMM_NODE_1, .id = CAN1_BUTTONS_CMD_FRAME_ID, .timeout_ms = 500.0F, .unpackMsg = unpack_can1_buttons_cmd },
};
static DbcComm_RxMsgType rx[] = {
    { .pInfo = &rx_info[0] },
};

static const DbcComm_TxMsgInfoType tx_info[] = {
    { .node = DBCCOMM_NODE_0, .id = CAN0_LED_STATUS_FRAME_ID, .period_ms = 100.0F, .packMsg = pack_can0_led_status },
};
static DbcComm_TxMsgType tx[] = {
    { .pInfo = &tx_info[0] },
};

static void (* const apply_rx[])(bool) = {
    apply_can1_buttons_cmd,
};

static const struct {
    uint8_t extended;
    uint8_t length;
} format[] = {
    { CAN1_BUTTONS_CMD_IS_EXTENDED, CAN1_BUTTONS_CMD_LENGTH },
};

static void receive(const hal_can_rx_event_t *event)
{
    DbcComm_CanMsgType msg = {0};
    uint8_t ch = event->controller;
    uint16_t i;

    if ((ch >= DBCCOMM_NODE_NUM) || (!dbc.enableNodeRx[ch]) ||
        (event->frame.dlc > sizeof(msg.data)) ||
        ((event->frame.id_type != HAL_CAN_ID_EXT) && (event->frame.id_type != HAL_CAN_ID_STD))) {
        return;
    }
    msg.id = event->frame.id;
    msg.extended = (event->frame.id_type == HAL_CAN_ID_EXT) ? 1U : 0U;
    msg.length = event->frame.dlc;
    /* 厂家入口按节点和 ID 立即清超时，先校验格式及 ISR 时间。 */
    for (i = 0U; i < dbc.rxMsgNum; i++) {
        if ((rx_info[i].node == (DbcComm_CanNodeType)ch) && (rx_info[i].id == msg.id) &&
            (format[i].extended == msg.extended) && (format[i].length == msg.length)) {
            if ((rx[i].timeoutCntMax != 0U) &&
                ((hal_systick_ms() - event->rx_at_ms) >= rx[i].timeoutCntMax)) {
                return;
            }
            last_rx[i] = event->rx_at_ms;
            (void)memcpy(msg.data, event->frame.data, msg.length);
            DbcComm_ReceiveCanMsg(&dbc, (DbcComm_CanNodeType)ch, &msg);
            break;
        }
    }
}

/* 厂家发送回调无返回值，主循环串行调用期间保存本次 HAL 受理结果。 */
static void submit(DbcComm_CanNodeType node, const DbcComm_CanMsgType *msg)
{
    hal_can_frame_t frame = {0};

    frame.id = msg->id;
    frame.id_type = (msg->extended != 0U) ? HAL_CAN_ID_EXT : HAL_CAN_ID_STD;
    frame.dlc = msg->length;
    (void)memcpy(frame.data, msg->data, frame.dlc);
    submission = hal_can_send_ch((uint8_t)node, &frame);
}

static hal_status_t send_event(uint16_t index)
{
    DbcComm_CanMsgType msg = {0};
    const DbcComm_TxMsgInfoType *info = tx[index].pInfo;

    if (!dbc.enableNodeTx[info->node]) {
        return HAL_ERR_NOT_READY;
    }
    info->packMsg(&dbc, &msg);
    if ((msg.length == 0U) || (msg.length > HAL_CAN_MAX_DLC)) {
        return HAL_ERR_PARAM;
    }
    dbc.sendCanMsg(info->node, &msg);
    return submission;
}

void dbc_routes_init(void)
{
    const DbcComm_ParamsType params = { .runFreq_kHz = 1.0F, .sendCanMsg = submit };

    uint16_t i;
    uint32_t now = hal_systick_ms();

    dbc.rxMsgArray = rx;
    dbc.rxMsgNum = (uint16_t)(sizeof(rx) / sizeof(rx[0]));
    dbc.txMsgArray = tx;
    dbc.txMsgNum = (uint16_t)(sizeof(tx) / sizeof(tx[0]));
    DbcComm_Init(&dbc, &params);
    DbcComm_EnableRx(&dbc, DBCCOMM_NODE_1, true);
    hal_can_set_rx_callback(&hal_can1, receive);
    DbcComm_EnableTx(&dbc, DBCCOMM_NODE_0, true);
    for (i = 0U; i < dbc.rxMsgNum; i++) {
        last_rx[i] = now;
    }
    for (i = 0U; i < dbc.txMsgNum; i++) {
        last_tx[i] = now;
    }
    apply_can1_buttons_cmd(false);
}

void dbc_routes_poll(void)
{
    uint16_t i;
    uint32_t now = hal_systick_ms();

    for (i = 0U; i < dbc.rxMsgNum; i++) {
        if ((!rx[i].isTimeout) && (rx[i].timeoutCntMax != 0U) &&
            ((now - last_rx[i]) >= rx[i].timeoutCntMax)) {
            rx[i].isTimeout = true;
            apply_rx[i](true);
        }
    }
    for (i = 0U; i < dbc.txMsgNum; i++) {
        uint32_t period = tx[i].periodCntMax;
        uint32_t elapsed = now - last_tx[i];
        if ((period != 0U) && (elapsed >= period)) {
            /* 跳过已错过的周期，保留相位，避免补发风暴。 */
            last_tx[i] = now - (elapsed % period);
            pending[i] = true;
        }
        if (pending[i]) {
            hal_status_t rc = send_event(i);
            pending[i] = (rc == HAL_ERR_CAN_TX_FULL);
            if ((rc != HAL_OK) && (!pending[i])) {
                submit_errors++;
            }
        }
    }
}
