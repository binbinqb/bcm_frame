/**
 * @file    sh_port.h
 * @brief   Shell 物理端口解析与平台装配 —— 把配置选择翻译成具体 hal_uart 实例
 *
 * @details 本头只做**纯映射**：`CONFIG_SHELL_PORT_UART_n` → `&hal_uartN`。
 *          全工程只有这一处决定 shell 挂在哪条 UART 上。
 *
 *          为什么端口映射不在 `middleware/shell` 里：
 *          `middleware/shell` 必须对平台零依赖（不 include 任何 `hal_xxx.h`），
 *          否则它无法在无 UART 的目标上复用，也无法单独做算法验证。
 *          端口选择属于**装配**职责，归属 `debug` 切面。
 *
 * @note    本头**不做**"端口是否已启用"的判断 —— 那是 `scripts/kconf.py`
 *          配置校验的职责（在生成工程之前失败，而不是让它编不过）。
 * @warning 关闭全部 UART 时 `SH_PORT_UART` 不可用，`boot_report.c` 的调用点
 *          由 `CONFIG_SHELL` 条件编译保护。
 *
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版。由 debug/shell/hal_sh_port.h 迁移而来：宏名 hal_sh_ 收敛为 sh_，新增 sh_io_t 适配函数声明与复位绑定；端口映射逻辑不变 |
 */

#ifndef SH_PORT_H
#define SH_PORT_H

#include "sh.h"

#include "hal_uart.h"
#include "autoconf.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup sh_port Shell 平台装配
 * @brief 把 hal_uart 适配成 @ref sh_io_t，并完成切面挂接
 * @ingroup debug
 * @{
 */

/** @brief Shell 绑定的 UART 实例（由 CONFIG_SHELL_PORT_UART_n 决定） */
#if defined(CONFIG_SHELL_PORT_UART_0)
#define SH_PORT_UART   (&hal_uart0)
#elif defined(CONFIG_SHELL_PORT_UART_1)
#define SH_PORT_UART   (&hal_uart1)
#elif defined(CONFIG_SHELL_PORT_UART_2)
#define SH_PORT_UART   (&hal_uart2)
#elif defined(CONFIG_SHELL_PORT_UART_3)
#define SH_PORT_UART   (&hal_uart3)
#else
#error "CONFIG_SHELL=y 但没有选中 CONFIG_SHELL_PORT_UART_n；scripts 配置校验应在此之前失败"
#endif

/**
 * @brief 把 UART 适配成 shell 的 I/O 通道并绑定
 * @param[in] uart UART 实例（如 @ref SH_PORT_UART），不得为 NULL
 * @retval HAL_OK        绑定成功
 * @retval HAL_ERR_PARAM @p uart 为 NULL
 * @pre  平台层已完成 `hal_uart_init()`；本函数**不碰硬件**
 * @note 幂等：重复调用只是重新赋值，不会重复初始化外设。
 */
hal_status_t sh_port_init(hal_uart_t *uart);

/**
 * @brief 把系统复位能力绑定给 shell（供 `*RST` 命令）
 * @details `middleware/shell` 不 include `hal_reset.h`（分层单向），
 *          复位能力经 @ref sh_bind_reset 注入。本函数在 @ref sh_port_init
 *          内自动调用一次，调用方无需单独处理。
 */
void sh_port_bind_reset(void);

/** @} */ /* end of defgroup sh_port */

#ifdef __cplusplus
}
#endif

#endif /* SH_PORT_H */
