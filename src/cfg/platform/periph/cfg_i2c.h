/**
 * @file    cfg_i2c.h
 * @brief   I2C 通道配置表（CVM014x）
 *
 * @details 一条通道：I2C0 —— PTA2=SDA / PTA3=SCL（复用 ALT3，开漏），
 *          PTE14=EEPROM_WP（1=写保护）。引脚取自项目既有 pinmux 表。
 *          波特率 100 kHz 来自 EEPROM 器件的常规上限（标准模式）。
 *
 * @note    按模块级开关；I2C 只有 1 个实例，实例级开关无意义。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：I2C 通道配置表声明 |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_I2C_H
#define CFG_I2C_H

#include <stdint.h>
#include "hal_fwd.h"         /* hal_i2c_t — 前向声明 */

/** @brief 单条 I2C 通道配置 */
typedef struct {
    const char *name;            /**< 通道名（调试/日志用） */
    hal_i2c_t  *bus;             /**< 指向 hal_i2c_t 实例 */
    uint32_t    default_baudrate;/**< 默认波特率（Hz） */
} cfg_i2c_channel_t;

/** @brief I2C 配置表（定义在 cfg_i2c.c） */
extern const cfg_i2c_channel_t cfg_i2c_channels[];

/** @brief 配置表项数 */
extern const uint8_t cfg_i2c_channel_count;

#endif /* CFG_I2C_H */
