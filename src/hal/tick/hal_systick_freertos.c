/**
 * @file hal_systick_freertos.c
 * @brief 调度器管理 SysTick，HAL 只配置 DWT。
 * @author  binbina
 * @version V1.0.2
 * @ingroup hal_systick
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 核对内核节拍为 1000 Hz，统一主频下限 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stdbool.h>
#include <stdint.h>

#include "hal_systick.h"

#include "autoconf.h"      /* CFG_USE_RTOS / CFG_RTOS_TICK_HZ / CFG_RTOS_TICKLESS_IDLE */

#include "FreeRTOS.h"
#include "task.h"

#if (CFG_USE_RTOS == 0)
#error "本文件只在 CONFIG_OS_FREERTOS=y 时参与构建；请检查 defconfig 与 resolved source set。"
#endif

#if (configTICK_RATE_HZ != CFG_RTOS_TICK_HZ) || (CFG_RTOS_TICK_HZ != 1000U)
#error "configTICK_RATE_HZ 必须等于 CFG_RTOS_TICK_HZ（1000）：hal_systick_ms() 的语义是毫秒，\
而 xTaskGetTickCount() 的单位是 tick —— 不一致会让所有把返回值当毫秒用的调用点静默偏移。"
#endif

#if (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY != 5)
#error "configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 必须为 5，与 hal_irq_cvm014x.c 的 \
HAL_IRQ_CRIT_PREEMPT 精确对齐 —— 否则「能否穿透临界区」与「能否调内核 API」两条边界错位。"
#endif

int hal_systick_init(uint32_t core_clock_hz, uint32_t period_ms)
{
    /* 契约：RTOS 下 tick 频率由 configTICK_RATE_HZ 决定（锁 1000）， */
    if ((core_clock_hz < 1000U) || (period_ms != 1U)) {
        return -1;
    }

    return hal_systick_impl_core_setup(core_clock_hz);
}

uint32_t hal_systick_ms(void)
{
    /* 唯一真源 = 内核 tick。configTICK_RATE_HZ == 1000 ⇒ 1 tick == 1 ms。 */
    return (uint32_t)xTaskGetTickCount();
}
