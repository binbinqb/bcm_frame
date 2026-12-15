/**
 * @file trcv_tja1042.c
 * @brief EVK TJA1042 收发器端口：STB 低为 NORMAL，高为 STANDBY。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 增加 EVK 双路 TJA1042 收发器端口 |
 */
#include "trcv_tja1042.h"

#include "hal_dio.h"
#include "periph/cfg_port.h"

/** @brief 网络号到 STB 引脚句柄的映射（NET0=CAN0，NET1=CAN1）。 */
static const HalDio_HandleType s_stb[MODE_NET_COUNT] = {
    &port_CAN0_STB,
    &port_CAN1_STB,
};

static Mode_Result tja1042_command(uint8_t net, CanTrcv_Mode mode)
{
    bool level;

    if (net >= MODE_NET_COUNT) {
        return MODE_INVALID;
    }
    if (mode == TRCV_NORMAL) {
        level = false;    /* STB=0：NORMAL */
    } else if (mode == TRCV_STANDBY) {
        level = true;     /* STB=1：STANDBY */
    } else {
        return MODE_UNSUPPORTED;
    }
    return (hal_dio_write(s_stb[net], level) == HAL_OK) ? MODE_OK : MODE_FAILED;
}

static const CanTrcv_Port s_tja1042 = {
    .modes = (uint8_t)((1U << TRCV_NORMAL) | (1U << TRCV_STANDBY)),
    .fixed_normal = false,
    .command = tja1042_command,
    .feedback = NULL,
    .wake_reason = NULL,
};

const CanTrcv_Port *TrcvTja1042_Port(void)
{
    return &s_tja1042;
}
