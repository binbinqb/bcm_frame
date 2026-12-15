/**
 * @file cfg_can.c
 * @brief 独立配置 CAN1 按钮输入和 CAN0 状态输出
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 独立配置 CAN1 按钮输入和 CAN0 状态输出 |
 */
#include "hal_can.h"
#include "periph/cfg_can.h"
#include "rgb_ids.h"

/* HAL 要求每路至少一个 RX 邮箱。CAN0 不注册接收业务。 */
static const hal_can_mb_filter_t filters[] = {
    { .id = STATUS_ID, .mask = HAL_CAN_ID_MAX_EXT, .id_type = HAL_CAN_ID_EXT },
    { .id = BUTTON_ID, .mask = HAL_CAN_ID_MAX_EXT, .id_type = HAL_CAN_ID_EXT }
};

static const hal_can_mb_cfg_t buses[] = {
    { .rx_filter = &filters[0], .rx_filter_num = 1U, .tx_mb_num = 2U, .baudrate = 250000U },
    { .rx_filter = &filters[1], .rx_filter_num = 1U, .tx_mb_num = 1U, .baudrate = 500000U }
};

const cfg_can_channel_t cfg_can_channels[CFG_CAN_COUNT] = {
    { .name = "CAN0", .bus = &hal_can0, .enabled = 1U, .mb = &buses[0] },
    { .name = "CAN1", .bus = &hal_can1, .enabled = 1U, .mb = &buses[1] },
    { .name = "CAN2" }
};
