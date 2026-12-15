/**
 * @file cfg_spi.c
 * @brief 开发板 LIS3DHTR 使用 SPI1 片选 3，四线模式。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立 CVM0146 PFlash 验证工程 |
 * | V1.0.1 | 2026-12-15 | binbina | 与板级配置文件命名统一 |
 */
#include "periph/cfg_spi.h"
#include "hal_port.h"

EXPORT_PORT(SPI1_SCK, HAL_PORT_AFPP, PTB14, 3);
EXPORT_PORT(SPI1_SDI, HAL_PORT_AFIN, PTB15, 3);
EXPORT_PORT(SPI1_SDO, HAL_PORT_AFPP, PTB16, 3);
EXPORT_PORT(SPI1_PCS3, HAL_PORT_AFPP, PTB17, 3);

const cfg_spi_channel_t cfg_spi_channels[] = {
    { .bus = &hal_spi1, .cfg = {
        .baudrate = 1000000U,
        .mode = HAL_SPI_MODE_3,
        .frame_bits = HAL_SPI_FRAME_8BIT,
        .pcs = 3U,
        .cs_polarity = HAL_SPI_CS_ACTIVE_LOW,
        .bit_order = HAL_SPI_BIT_ORDER_MSB_FIRST
    } }
};
const uint8_t cfg_spi_channel_count = 1U;
