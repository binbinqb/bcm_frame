/**
 * @file hal_systick.h
 * @brief 毫秒时基与 DWT 测量。阻塞延时只用于启动和短硬件等待。
 * @author  binbina
 * @version V1.1.2
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-28 | binbina | 新增 @ref hal_systick_cycles_to_us：把 DWT 周期数换算成微秒（T06 每轮预算需要，板级不再自猜主频）。存量文件首次修改时建表，不补造历史 |
 * | V1.1.1 | 2026-12-15 | binbina | 明确裸机和 RTOS 的周期与主频限制 |
 * | V1.1.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_SYSTICK_H
#define HAL_SYSTICK_H

#include "hal_comm.h"

/**
 * @brief 配置周期性 SysTick 中断
 * @param [in] core_clock_hz 内核时钟频率(Hz), 用于计算重装载值
 * @param [in] period_ms 中断周期，固定传 1（毫秒）
 * @return 执行结果
 * @retval 0 成功
 * @retval -1 主频不足 1000 Hz、周期非 1 ms 或硬件配置失败
 * @note 应在启动期调用一次。
 */
int hal_systick_init(uint32_t core_clock_hz, uint32_t period_ms);

/**
 * @brief 读单调递增的本地时间
 * @return 自 @ref hal_systick_init 起的毫秒数(32 位回绕)
 * @note 与 @ref hal_systick_elapsed 配合使用时, uint32_t 回绕安全。
 */
uint32_t hal_systick_ms(void);

/**
 * @brief 判断自 start_ms 起是否已超时(非阻塞)
 * @param [in] start_ms 起始时刻(取自 @ref hal_systick_ms)
 * @param [in] timeout_ms 超时门限(ms)
 * @retval true 已到达/超过门限
 * @retval false 尚未到达
 */
bool hal_systick_elapsed(uint32_t start_ms, uint32_t timeout_ms);

/**
 * @brief 毫秒级阻塞延时
 * @param [in] delay_ms 延时长度(ms)
 * @warning 阻塞实现 —— 只用于 bring-up 或短硬件建立延时, 勿放入高频路径。
 */
void hal_systick_delay_ms(uint32_t delay_ms);

/**
 * @brief 微秒级阻塞延时
 * @param [in] delay_us 延时长度(µs)
 * @note DWT 由 @ref hal_systick_init 使能; 本函数只读取不清零 CYCCNT, 因而不影响 @ref hal_systick_cycles 的连续性。
 */
void hal_systick_delay_us(uint32_t delay_us);

/**
 * @brief 读取 DWT 周期计数器当前值
 * @return CYCCNT 计数值(自 @ref hal_systick_init 清零起累加)
 * @pre @ref hal_systick_init 已调用(否则 DWT 未使能, 读数恒为 0)。
 * @warning 仅用于测量、诊断与 bring-up 插桩; 不得进入高频业务路径。 需 µs 级延时请用 @ref hal_systick_delay_us。
 */
uint32_t hal_systick_cycles(void);

/**
 * @brief 把 DWT 周期数换算成微秒
 * @param [in] cycles 周期数（两次 @ref hal_systick_cycles 的无符号差值）
 * @return 微秒数；@ref hal_systick_init 未调用（主频未知）时返回 0
 * @details 换算用内核主频（init 时缓存），不假设 120 MHz——换主频或换板 不需要改测量代码。内部按 64 位算乘除，35.8 s 满量程也不溢出。
 * @note 只做换算、不读硬件，可在任意上下文调用；用于事后打印/判据， 不要放进高频循环里逐次调用。
 */
uint32_t hal_systick_cycles_to_us(uint32_t cycles);

/**
 * @brief 取时基使用的主频
 * @return 内核主频(Hz)；@ref hal_systick_init 未调用时返回 0
 * @note 供需要"把 µs 预算换算成周期数"的调用方使用（如板级每轮预算比较）， 避免各自把 120 MHz 写死。
 */
uint32_t hal_systick_core_hz(void);

/**
 * @brief 静默 SysTick 中断（关 `SysTick->CTRL.TICKINT`），时基计数暂停
 * @pre 时基已初始化。仅在休眠入口调用，醒后配对调用 hal_systick_irq_resume。
 * @warning 清除已挂起的节拍以免 WFI 立即返回。暂停期间不补偿软件时间。
 * @note 保留 LOAD、VAL 和 ENABLE，仅关闭 TICKINT 并清挂起位。
 */
void hal_systick_irq_suspend(void);

/**
 * @brief 恢复 SysTick 中断（与 @ref hal_systick_irq_suspend 配对）
 * @pre @ref hal_systick_irq_suspend 已调用（重复调用无害：只置位）。
 */
void hal_systick_irq_resume(void);

/**
 * @brief 内部：缓存内核时钟 + 一次性使能 DWT 周期计数器
 * @param [in] core_clock_hz 内核时钟频率(Hz)
 * @return 执行结果
 * @retval 0 成功
 * @retval -1 主频为零或 DWT 未开始计数
 * @warning 不属于对外契约，应用层与上层模块不得调用 （仅 hal_systick 的平台实现文件可用）。
 */
int hal_systick_impl_core_setup(uint32_t core_clock_hz);

#endif /* HAL_SYSTICK_H */
