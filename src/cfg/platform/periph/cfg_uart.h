/**
 * @file    cfg_uart.h
 * @brief   UART 通道配置表（CVM014x）
 *
 * @details 设计约定：
 *          - 每路 UART 对应一个硬件实例、一份 hal_uart_t；
 *          - `cfg_uart_channels[]` 定义所有**已启用**通道，`hal_uart_start()` 遍历表初始化；
 *          - 新增通道只需在表中添加一行；
 *          - 本文件只有**纯数据表**，不含任何逻辑（cfg 层禁 if/switch/驱动）；
 *          - UART 引脚（TX/RX 的 ALT 复用）在 cfg_port.c 用 EXPORT_PORT 注册。
 *
 * @section CFG_UART_TRIM 实例裁剪
 *          表项受 `CONFIG_UART_n` 保护：实例关掉 ⇒ 该行不编入 ⇒
 *          对应 `hal_uartN` 不被引用，其平台源文件也不在源清单里。
 *          `CONFIG_UART=y` 但一个实例都没选时，scripts 的配置校验会在**生成前**失败，
 *          不会产出"表为空"的非法工程。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：UART 通道配置表声明，表项按实例开关裁剪 |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_UART_H
#define CFG_UART_H

#include <stdint.h>
#include "hal_fwd.h"         /* hal_uart_t — 前向声明 */
#include "hal_types.h"       /* hal_uart_cfg_t — 按值内嵌，需完整定义 */

/** @brief 单条 UART 通道配置 */
typedef struct {
    const char      *name;   /**< 通道名（调试/日志用） */
    hal_uart_t      *uart;   /**< 指向 hal_uart_t 实例 */
    hal_uart_cfg_t   cfg;    /**< 通道参数（波特率/模式/流控） */
} cfg_uart_channel_t;

/** @brief UART 配置表（定义在 cfg_uart.c） */
extern const cfg_uart_channel_t cfg_uart_channels[];

/** @brief 配置表项数（随实例裁剪变化，运行期只读） */
extern const uint8_t cfg_uart_channel_count;

#endif /* CFG_UART_H */
