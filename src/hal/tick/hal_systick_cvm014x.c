/**
 * @file hal_systick_cvm014x.c
 * @brief 裸机专用，每次中断累加一毫秒。
 * @author  binbina
 * @version V2.0.2
 * @ingroup hal_systick
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V2.0.1 | 2026-12-15 | binbina | 拒绝非 1 ms 周期和零重装计数 |
 * | V2.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stdbool.h>
#include <stdint.h>

#include "hal_systick.h"

/* 顺序不可颠倒：CVM014x.h（设备头）提供 __FPU_PRESENT 等 CMSIS 设备配置宏， */
#include "drivers/cpu/cva/CVM014x.h"
#include "drivers/cpu/cmsis/core_cm4.h"   /* SysTick_Config() / SysTick_Handler 向量名 */

static volatile uint32_t s_tick_ms;   /**< 1ms 节拍计数（仅中断累加） */

/** @brief SysTick 1ms 中断：只计数 */
void SysTick_Handler(void)
{
    s_tick_ms++;
}

int hal_systick_init(uint32_t core_clock_hz, uint32_t period_ms)
{
    if ((core_clock_hz < 1000U) || (period_ms != 1U)) {
        return -1;
    }

    /* 与 OS 无关的部分（缓存内核时钟 + 使能 DWT）下沉到 common，两版共用 */
    if (hal_systick_impl_core_setup(core_clock_hz) != 0) {
        return -1;
    }

    s_tick_ms = 0U;

    /* CMSIS 同时把 SysTick 设为最低优先级。 */
    if (SysTick_Config(core_clock_hz / 1000U) != 0) {
        return -1;
    }
    return 0;
}

uint32_t hal_systick_ms(void)
{
    return s_tick_ms;
}
