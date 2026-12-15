/**
 * @file hal_irq.h
 * @brief 外设中断优先级与 BASEPRI 临界区，优先级 0 至 4 可穿透。
 * @author  binbina
 * @version V1.0.5
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次把临界区分界 HAL_IRQ_CRIT_PREEMPT 与嵌套容量 HAL_IRQ_CRIT_MAX_NEST 上提为本头公共契约，并写明超限行为（返修 R2） |
 * | V1.0.2 | 2026-10-26 | binbina | 明确保存容量为设计上限，移除未经本轮实测的嵌套深度结论 |
 * | V1.0.3 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.4 | 2026-12-15 | binbina | 更正 hal_irq_init 注释的优先级分组描述，与实现 PRIGROUP=3（4 位抢占）一致 |
 * | V1.0.5 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_IRQ_H
#define HAL_IRQ_H

#include "hal_comm.h"
#include "hal_types.h"     /* hal_irq_id_t — 中断 ID 数据契约(B3 下沉, 供 cfg_irq 共享) */

#ifndef HAL_IRQ_CRIT_PREEMPT
#define HAL_IRQ_CRIT_PREEMPT     (5U)
#endif

/**
 * @brief 临界区嵌套容量的保存栈深度（上层必须知道这个上限）
 * @warning 若将来确有 >8 层嵌套，必须同时增大本容量并补充验证， 不能只改调用点。
 */
#ifndef HAL_IRQ_CRIT_MAX_NEST
#define HAL_IRQ_CRIT_MAX_NEST    (8U)
#endif

/**
 * @brief 初始化: 优先级分组(4 位全抢占 + 0 子优先, PRIGROUP=3, 配置值即硬件 level 0~15) + SysTick 优先级 + 应用 cfg_irq 表
 * @details 幂等; 须在 ShellPort_Init 等一切外设中断使能之前调用。
 */
void hal_irq_init(void);

/**
 * @brief 进入临界区: 抬 BASEPRI 至屏蔽阈值 + 嵌套计数
 * @note 可重入（嵌套计数）; 任务上下文与优先级 ≥5 的 ISR 中调用安全。
 */
void hal_irq_critical_enter(void);

/**
 * @brief 退出临界区: 嵌套计数归零才放开全部中断
 * @note 与 @ref hal_irq_critical_enter 配对; depth 已为 0 时重复调用静默无害 （防御非配对调用 —— 报错或提前放开都是更坏的结果）。
 */
void hal_irq_critical_exit(void);

/**
 * @brief 使能指定中断(薄转发)
 * @param [in] irqn 非负 IRQn 枚举值
 */
void hal_irq_enable(uint16_t irqn);

/**
 * @brief 禁能指定中断(薄转发)
 * @param [in] irqn 非负 IRQn 枚举值
 */
void hal_irq_disable(uint16_t irqn);

/**
 * @brief 清除指定中断挂起标志(薄转发)
 * @param [in] irqn 非负 IRQn 枚举值
 */
void hal_irq_clear_pending(uint16_t irqn);

void hal_irq_enable_id(hal_irq_id_t id);
void hal_irq_disable_id(hal_irq_id_t id);
void hal_irq_clear_pending_id(hal_irq_id_t id);
/**
 * @}
 */

/**
 * @brief 保存并关闭除 @p keep 之外的全部 NVIC 中断，同时清掉全部挂起标志
 * @param [in] keep 唯一保留使能的中断 ID（低功耗场景传唤醒源，如 `HAL_IRQ_PORTA`）
 */
void hal_irq_suspend_all_except(hal_irq_id_t keep);

/**
 * @brief 恢复 @ref hal_irq_suspend_all_except 之前保存的中断使能状态
 * @note 未处于挂起态时调用为无害空操作。
 */
void hal_irq_restore_all(void);
/**
 * @}
 */

#endif /* HAL_IRQ_H */
