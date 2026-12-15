/**
 * @file    cfg_i2c.c
 * @brief   I2C 通道配置表实现（纯数据，零逻辑）
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：I2C0 通道表（EEPROM，100 kHz） |
 *
 * @ingroup cfg_periph
 */

#include "periph/cfg_i2c.h"
#include "hal_i2c.h"        /* hal_i2c0 实例声明 */

const cfg_i2c_channel_t cfg_i2c_channels[] = {
    {   /* I2C0 — EEPROM 总线，100 kHz（标准模式） */
        .name             = "I2C0",
        .bus              = &hal_i2c0,
        .default_baudrate = 100000UL,
    },
};

const uint8_t cfg_i2c_channel_count =
    (uint8_t)(sizeof(cfg_i2c_channels) / sizeof(cfg_i2c_channels[0]));
