/**
 * @file    boot_report.h
 * @brief   装配失败报告 —— 把"卡在哪一步"用轮询串口吐出来
 *
 * @details 本头文件只暴露**一个**函数，给装配层（`board_init`）在失败分支调用。
 *          之所以单独抽出来：控制台端口是谁（`SH_PORT_UART`）、怎么发（阻塞轮询）
 *          属于 `debug` 切面的知识，装配层不该知道。
 *
 *          @section BRH_WHY 为什么不能直接用 shell 输出
 *          shell 的端口绑定与横幅在 `board_attach` 里完成，而它是装配步骤表的
 *          **最后一条** —— 失败恰恰发生在它之前。此时 `sh_print` 会静默丢弃
 *          （TX 环未就绪），现场看到的只是"横幅没出来"，没有任何失败线索。
 *          所以这里绕开 shell，直调 `hal_uart_write` 的阻塞路径：
 *          **纯轮询、不依赖中断、不依赖 SysTick、有界超时**。
 *
 * @note    遵守 MISRA C:2012 Required 规则。
 *
 * @author  binbina
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-11-03 | binbina | 建立。起因：`cantp` 配置被核心拒掉导致 `board_init` 中止，整机静默 —— 见[上板验证记录](../../../doc/bcm_frame/40-记录/实施交接/诊断规范对齐-上板验证-2026-11-03.md) §3 |
 *
 * @ingroup debug_cmd
 */

#ifndef BOOT_REPORT_H
#define BOOT_REPORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 输出"装配失败：步骤名 + 返回码"，随后**不做任何恢复动作**
 *
 * @details 调用时机：`board_init` 的失败分支，**在 `return rc` 之前**。
 *          输出形如：
 *          @code
 *          [boot] INIT FAILED: step=cantp rc=-1
 *          [boot] business halted (main spins; no shell attached)
 *          @endcode
 *          第二行是刻意加的：现场看到"只打印两行就没有提示符"时，
 *          能立刻分辨"装配中止"与"跑飞/HardFault"，不用再猜。
 *
 * @param[in] step 失败的步骤名（`s_init_steps[].name`），NULL 时按 `"?"` 输出
 * @param[in] rc   该步骤的原始返回码（HAL 为负值域，原样打印不做改写）
 *
 * @note **不主动重初始化外设**：只在控制台"本来就已经起来"时才真的输出。
 *       `hal_init` 早期失败时外设时钟未必使能，在未就绪的时钟树上配寄存器可能引
 *       总线错误 —— 那是把"静默"换成"HardFault"，比原问题更糟。所以这里**直接调**
 *       `hal_uart_write`，它自带未初始化保护（返回 `NOT_INIT`），控制台没起来时
 *       本函数自然静默 —— 这正是应得的语义，而不是缺陷。
 * @note 不分配内存、不使用 `printf`/`stdio`、不加锁、可在任意单核上下文调用。
 * @warning 唯一副作用是**多花约 1 ms**（115200 下约 90 字节）。不要把它放进
 *      周期路径或 ISR。
 */
void BootReport_InitFailure(const char *step, int32_t rc);

#ifdef __cplusplus
}
#endif

#endif /* BOOT_REPORT_H */
