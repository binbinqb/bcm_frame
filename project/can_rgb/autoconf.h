/**
 * @file autoconf.h
 * @brief 双路 CAN 裸机配置
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 双路 CAN 裸机配置 |
 */
#ifndef RGB_AUTOCONF_H
#define RGB_AUTOCONF_H
#define CONFIG_SOC_CVM0146 1
#define CONFIG_OS_BAREMETAL 1
#define CFG_USE_RTOS 0
#define CONFIG_CAN 1
#define CONFIG_CAN_0 1
#define CONFIG_CAN_1 1
#endif
