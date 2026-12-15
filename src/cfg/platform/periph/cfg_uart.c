/**
 * @file    cfg_uart.c
 * @brief   UART 通道配置表实现（CVM014x）
 *
 * @details 全部通道为 115200-8N1、中断接收、无流控：
 *          | 通道  | 引脚（TX/RX）        | 用途 |
 *          |-------|----------------------|------|
 *          | UART0 | 未分配（引脚待原理图） | 预留 |
 *          | UART1 | 未分配（引脚待原理图） | 预留 |
 *          | UART2 | PTE12 / PTD17        | Shell 入口 |
 *          | UART3 | 未分配（引脚待原理图） | 预留 |
 *
 *          ⚠ **表项与引脚是两件事**：本表只给"波特率/模式/流控"，
 *          引脚复用由 `cfg_port.c` 的 `EXPORT_PORT(UART2_*)` 负责。
 *          因此 UART0/1/3 即使启用也没有物理引脚 —— 它们能编译链接，
 *          但**上板不会通信**。这一点在 WB-03 交付报告里单列，不当作已验证。
 *
 * @note    `hal_uart_cmd.c` 的 `list` 命令会无检查地解引用 `ch->uart`，
 *          所以**不要**用 NULL 占位行表达"空表"；空表语义是 `count = 0`，
 *          由"UART=y 但无实例"在配置阶段被拒绝来保证不会出现。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：UART 通道表（当前仅 UART2 = PTD17/PTE12，115200） |
 *
 * @ingroup cfg_periph
 */

#include <stddef.h>

#include "periph/cfg_uart.h"
#include "hal_uart.h"       /* hal_uartN 实例声明 */
#include "autoconf.h"

const cfg_uart_channel_t cfg_uart_channels[] = {
#if defined(CONFIG_UART_0)
    {   /* UART0 — 预留（引脚待原理图） */
        .name = "UART0",
        .uart = &hal_uart0,
        .cfg  = {
            .baud    = HAL_UART_BAUD_115200,
            .rx_mode = HAL_UART_RX_MODE_INTERRUPT,
            .flow    = HAL_UART_FLOW_NONE,
            .lin     = 0U,
        },
    },
#endif
#if defined(CONFIG_UART_1)
    {   /* UART1 — 预留（引脚待原理图） */
        .name = "UART1",
        .uart = &hal_uart1,
        .cfg  = {
            .baud    = HAL_UART_BAUD_115200,
            .rx_mode = HAL_UART_RX_MODE_INTERRUPT,
            .flow    = HAL_UART_FLOW_NONE,
            .lin     = 0U,
        },
    },
#endif
#if defined(CONFIG_UART_2)
    {   /* UART2 — Shell 入口（PTD17=RX, PTE12=TX，与 pinmux 表一致） */
        .name = "UART2",
        .uart = &hal_uart2,
        .cfg  = {
            .baud    = HAL_UART_BAUD_115200,
            .rx_mode = HAL_UART_RX_MODE_INTERRUPT,
            .flow    = HAL_UART_FLOW_NONE,
            .lin     = 0U,
        },
    },
#endif
#if defined(CONFIG_UART_3)
    {   /* UART3 — 预留（引脚待原理图） */
        .name = "UART3",
        .uart = &hal_uart3,
        .cfg  = {
            .baud    = HAL_UART_BAUD_115200,
            .rx_mode = HAL_UART_RX_MODE_INTERRUPT,
            .flow    = HAL_UART_FLOW_NONE,
            .lin     = 0U,
        },
    },
#endif
};

const uint8_t cfg_uart_channel_count =
    (uint8_t)(sizeof(cfg_uart_channels) / sizeof(cfg_uart_channels[0]));
