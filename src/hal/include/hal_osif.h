/**
 * @file hal_osif.h
 * @brief 短临界区保存并恢复 PRIMASK，禁止等待、打印或调用驱动。
 * @author  binbina
 * @version V1.1.3
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-26 | binbina | 初版最小 OS 适配（仅临界区）；实现改为 PRIMASK 保存/恢复，以覆盖优先级 0~4 的 ISR 写入者（返修 R3） |
 * | V1.1.1 | 2026-10-26 | binbina | 明确禁止 NMI/HardFault 使用，时长需测量完整临界区 |
 * | V1.1.2 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * @ingroup hal_comm
 * | V1.1.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_OSIF_H
#define HAL_OSIF_H

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_osif 最小 OS 适配
 * @brief 跨上下文（任务 / ISR，含优先级 0~4）共用的最小组件 @ingroup hal_comm @{
 */

/** @brief 临界区令牌 = 进入前的 PRIMASK 值 */
typedef uint32_t hal_osif_crit_t;

/**
 * @brief 进入临界区（屏蔽全部可屏蔽中断）
 * @return 令牌（进入前的 PRIMASK），必须传给 @ref hal_osif_critical_exit
 * @pre 可在任务上下文与任意优先级的 ISR中调用（含 0~4）。 仅限可屏蔽中断；禁止 NMI/HardFault 调用，它们能穿透 PRIMASK。
 * @post 中断被屏蔽；退出时恢复到进入前的状态，不是无条件全开。
 * @note 支持嵌套：每层各自保存进入前的 PRIMASK。
 * @warning 临界区必须极短（只更新几条语句的共享变量）。本接口不提供 超时或失败返回 —— 因为它不应该被用在需要等待的场景里。
 */
hal_osif_crit_t hal_osif_critical_enter(void);

/**
 * @brief 退出临界区，恢复到进入前的屏蔽状态
 * @param [in] token @ref hal_osif_critical_enter 的返回值
 * @note 非配对调用（无对应 enter）会按传入值写回 PRIMASK，调用方必须保证配对。
 */
void hal_osif_critical_exit(hal_osif_crit_t token);

/**
 * @}
 */ /* end of defgroup hal_osif */

#ifdef __cplusplus
}
#endif

#endif /* HAL_OSIF_H */
