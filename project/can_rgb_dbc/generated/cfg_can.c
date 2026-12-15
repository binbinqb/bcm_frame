/**
 * @file cfg_can.c
 * @brief 自动生成的 CAN 通道与邮箱配置，请修改 DBC 和网络配置。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 独立配置 CAN1 按钮输入和 CAN0 状态输出 |
 * | V1.1.0 | 2026-12-15 | Codex | 邮箱 ID 引用 cantools 生成的 DBC 定义 |
 * | V1.2.0 | 2026-12-15 | Codex | 从生成文件装载通道及邮箱表 |
 * | V1.3.0 | 2026-12-15 | Codex | 直接生成独立编译的通道和邮箱配置，复用公共配置头 |
 * | V1.4.0 | 2026-12-15 | Codex | 按独立矩阵生成通道配置、周期调度及超时替代值 |
 */
#include "hal_can.h"
#include "periph/cfg_can.h"
#include "can0.h"
#include "can1.h"

static const hal_can_mb_filter_t filters0[] = {
    { .id = CAN0_LED_STATUS_FRAME_ID, .mask = HAL_CAN_ID_MAX_EXT, .id_type = HAL_CAN_ID_EXT },
};
_Static_assert(1U <= HAL_CAN0_RX_MB_CAP, "RX cap");
_Static_assert(2U <= HAL_CAN_TX_MB_CAP, "TX cap");
_Static_assert(3U <= HAL_CAN_MB_IRQ_COVER, "IRQ coverage");
static const hal_can_mb_cfg_t bus0 = {
    .rx_filter = filters0, .rx_filter_num = 1U,
    .tx_mb_num = 2U, .baudrate = 250000U
};

static const hal_can_mb_filter_t filters1[] = {
    { .id = CAN1_BUTTONS_CMD_FRAME_ID, .mask = HAL_CAN_ID_MAX_EXT, .id_type = HAL_CAN_ID_EXT },
};
_Static_assert(1U <= HAL_CAN1_RX_MB_CAP, "RX cap");
_Static_assert(1U <= HAL_CAN_TX_MB_CAP, "TX cap");
_Static_assert(2U <= HAL_CAN_MB_IRQ_COVER, "IRQ coverage");
static const hal_can_mb_cfg_t bus1 = {
    .rx_filter = filters1, .rx_filter_num = 1U,
    .tx_mb_num = 1U, .baudrate = 500000U
};

const cfg_can_channel_t cfg_can_channels[CFG_CAN_COUNT] = {
    [0] = { .name = "CAN0", .bus = &hal_can0, .enabled = 1U, .mb = &bus0 },
    [1] = { .name = "CAN1", .bus = &hal_can1, .enabled = 1U, .mb = &bus1 },
};
