/**
 * @file autoconf.h
 * @brief 开发板裸机配置。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立 CVM0146 PFlash 验证工程 |
 */
#ifndef EVK_AUTOCONF_H
#define EVK_AUTOCONF_H
#define CONFIG_SOC_CVM0146 1
#define CONFIG_OS_BAREMETAL 1
#define CFG_USE_RTOS 0
#define CONFIG_UART 1
#define CONFIG_UART_2 1
#define CONFIG_CAN 1
#define CONFIG_CAN_0 1
#define CONFIG_CAN_1 1
#define CONFIG_I2C 1
#define CONFIG_I2C_0 1
#define CONFIG_SPI 1
#define CONFIG_SPI_1 1
#define CONFIG_ADC 1
#define CONFIG_ADC_0 1
#define CONFIG_ADC_1 1
#endif
