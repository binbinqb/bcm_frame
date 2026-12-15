/**
 * @file periph/cfg_spi.h
 * @brief 仅为 EVK 提供 SPI1 配置。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立 CVM0146 PFlash 验证工程 |
 */
#ifndef EVK_CFG_SPI_H
#define EVK_CFG_SPI_H
#include "hal_spi.h"
typedef struct {
    hal_spi_t *bus;
    hal_spi_cfg_t cfg;
} cfg_spi_channel_t;
extern const cfg_spi_channel_t cfg_spi_channels[];
extern const uint8_t cfg_spi_channel_count;
#endif
