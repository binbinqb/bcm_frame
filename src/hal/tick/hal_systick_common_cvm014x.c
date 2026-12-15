/**
 * @file hal_systick_common_cvm014x.c
 * @brief 裸机与 RTOS 共享 DWT 计时和无符号回绕处理。
 * @author  binbina
 * @version V1.1.2
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-28 | binbina | 新增 hal_systick_cycles_to_us()：T06 每轮预算测量用；64 位中间量避免满量程溢出。存量文件首次修改时建表 |
 * | V1.1.1 | 2026-12-15 | binbina | 检查 DWT 启动，微秒换算改用 64 位并分段等待，避免乘法溢出 |
 * @ingroup hal_systick
 * | V1.1.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stdbool.h>
#include <stdint.h>

#include "hal_systick.h"

/* 顺序不可颠倒：CVM014x.h（设备头）提供 __FPU_PRESENT 等 CMSIS 设备配置宏， */
#include "drivers/cpu/cva/CVM014x.h"
#include "drivers/cpu/cmsis/core_cm4.h"   /* DWT / CoreDebug */

/** @brief 内核时钟频率(Hz)：由 `hal_systick_impl_core_setup` 缓存，供 µs 延时换算 */
static uint32_t s_core_hz;

int hal_systick_impl_core_setup(uint32_t core_clock_hz)
{
    if (core_clock_hz == 0U) {
        return -1;
    }

    s_core_hz = 0U;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;
    DWT->CYCCNT       = 0U;

    /* 首次延时前确认计数器可用，避免自检本身卡在等待中。 */
    for (uint32_t probe = 0U; probe < 32U; probe++) {
        if (DWT->CYCCNT != 0U) {
            s_core_hz = core_clock_hz;
            return 0;
        }
    }
    return -1;
}

bool hal_systick_elapsed(uint32_t start_ms, uint32_t timeout_ms)
{
    /* 时基由具体实现提供（裸机 = SysTick 中断计数 / RTOS = 内核 tick）。 */
    return (bool)((hal_systick_ms() - start_ms) >= timeout_ms);
}

void hal_systick_delay_ms(uint32_t delay_ms)
{
    uint32_t start = hal_systick_ms();

    /* 忙等，**不**让出 CPU —— 即使 RTOS 下也如此（本文件不认识 OS）。 */
    while ((hal_systick_ms() - start) < delay_ms) {
        /* 空转等待 */
    }
}

void hal_systick_delay_us(uint32_t delay_us)
{
    /* 先乘后除并向上取整，避免非整 MHz 时钟造成短延时。 */
    uint64_t remaining = (((uint64_t)delay_us * s_core_hz) + 999999ULL) / 1000000ULL;

    while (remaining > 0ULL) {
        /* 单段不超过半圈，给抢占和计数器回绕留出余量。 */
        uint32_t chunk = (remaining > (UINT32_MAX / 2U)) ?
                         (UINT32_MAX / 2U) : (uint32_t)remaining;
        uint32_t start = DWT->CYCCNT;

        while ((DWT->CYCCNT - start) < chunk) {
            /* DWT 在运行状态下自由计数。 */
        }
        remaining -= chunk;
    }
}

uint32_t hal_systick_core_hz(void)
{
    return s_core_hz;
}

uint32_t hal_systick_cycles_to_us(uint32_t cycles)
{
    if (s_core_hz == 0U) {
        return 0U;      /* 未初始化: 主频未知, 不猜 */
    }

    /* 64 位中间量: 35.8 s 满量程 × 1e6 已超出 32 位 */
    return (uint32_t)(((uint64_t)cycles * 1000000ULL) / (uint64_t)s_core_hz);
}

uint32_t hal_systick_cycles(void)
{
    /* 幂等使能: 覆盖"init 之前被调用"或"TRCENA 被外部清掉"两种情况 */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    return DWT->CYCCNT;
}

void hal_systick_irq_suspend(void)
{
    SysTick->CTRL &= ~SysTick_CTRL_TICKINT_Msk;
    /* 清除已挂起的节拍，避免 WFI 立即返回。 */
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
}

/** @brief 恢复 SysTick 中断（接口与语义见 hal_systick.h） */
void hal_systick_irq_resume(void)
{
    SysTick->CTRL |= SysTick_CTRL_TICKINT_Msk;
}
