/**
 * @file hal_osif.c
 * @brief 保存和恢复 PRIMASK，仅保护短时共享访问。
 * @author  binbina
 * @version V1.1.3
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-26 | binbina | 初版最小 OS 适配实现；由 BASEPRI 改为 PRIMASK，并附 FreeRTOS 优先级分界编译期核对（返修 R3） |
 * | V1.1.1 | 2026-10-26 | binbina | 保存恢复 PRIMASK 时增加同步边界，删除未经测量的时长推算 |
 * | V1.1.2 | 2026-12-15 | binbina | 精简临界区设计说明，更新文档位置 |
 * @ingroup hal_osif
 * | V1.1.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_osif.h"
#include "autoconf.h"
#include "drivers/cpu/cva/CVM014x.h"     /* __get_PRIMASK / __set_PRIMASK / __NVIC_PRIO_BITS */

#if defined(CONFIG_OS_FREERTOS)
#include "FreeRTOS.h"
#include "hal_irq.h"                     /* HAL_IRQ_CRIT_PREEMPT */
#endif

hal_osif_crit_t hal_osif_critical_enter(void)
{
    uint32_t saved_primask = (uint32_t)__get_PRIMASK();

    __disable_irq();
    __DSB();
    __ISB();
    return (hal_osif_crit_t)saved_primask;
}

void hal_osif_critical_exit(hal_osif_crit_t token)
{
    __DMB();
    __set_PRIMASK((uint32_t)token);
    __ISB();
}

#if defined(CONFIG_OS_FREERTOS)

#define HAL_OSIF_PRIO_SHIFT   (8U - (uint32_t)__NVIC_PRIO_BITS)

_Static_assert(
    ((uint32_t)HAL_IRQ_CRIT_PREEMPT << HAL_OSIF_PRIO_SHIFT)
        == (uint32_t)configMAX_SYSCALL_INTERRUPT_PRIORITY,
    "HAL_IRQ_CRIT_PREEMPT disagrees with configMAX_SYSCALL_INTERRUPT_PRIORITY: "
    "HAL BASEPRI boundary and FreeRTOS API-callable boundary must be the same line");
#endif /* CONFIG_OS_FREERTOS */
