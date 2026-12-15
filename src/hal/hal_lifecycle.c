/**
 * @file hal_lifecycle.c
 * @brief 按复位、时钟、引脚、外设、监控顺序启动。
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次 ADC/I2C 的初始化分支改用模块级开关 CONFIG_ADC / CONFIG_I2C，与 Kconfig 和源清单统一（返修 R4） |
 * | V2.0.0 | 2026-12-15 | binbina | 时基失败跳过无效探测，报告后返回硬件错误 |
 * @ingroup hal_lifecycle
 * | V2.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal.h"

#include "hal_reset.h"
#include "hal_clock.h"
#include "hal_irq.h"
#include "hal_port.h"
#include "hal_dio.h"
#include "hal_adc.h"
#include "hal_i2c.h"
#include "hal_spi.h"
#include "hal_uart.h"
#include "hal_pwm.h"
#include "hal_cache.h"
#include "hal_dflash.h"
#include "hal_cmu.h"
#include "hal_systick.h"
#include "hal_wdg.h"

#include "autoconf.h"       /* CFG_USE_RTOS —— 时基自检的构建差异 */
#include <stdint.h>

/**
 * 启动阶段诊断快照，供启动判定和报告使用。
 */
static hal_boot_info_t s_info;

/** @brief `Hal_Init()` 测得的核心时钟频率（Hz），供 `Hal_Start()` 使用。 */
static uint32_t s_core_clk_hz;

/**
 * 时基自检的采样窗口（µs）—— 引入前为 10000，判定门限为 10 ms
 */
#define HAL_LC_TICK_PROBE_US   10000U
#define HAL_LC_TICK_MIN_MS     10U

/**
 * 时基自检状态：0=FAIL / 1=OK / 2=不适用（RTOS 下调度器尚未启动）
 */
#define HAL_LC_TICK_FAIL       0U
#define HAL_LC_TICK_OK         1U
#define HAL_LC_TICK_NA         2U

hal_status_t Hal_EarlyInit(void)
{
    /* RESET init — 最先锁存复位原因（RCM 复位后不清零, 越早读越可靠）。 */
    if (hal_reset_init() != HAL_OK) {
        for (;;) {
        }
    }

    (void)hal_reset_clear_cause();
    return HAL_OK;
}

hal_status_t Hal_Init(void)
{
    /* 时钟不可用时禁止继续配置外设。 */
    if (hal_clock_init() != HAL_OK) {
        for (;;) {
        }
    }
    if (hal_clock_cfg_apply() != HAL_OK) {
        for (;;) {
        }
    }
    if ((hal_clock_get_freq(HAL_CLOCK_CORE, &s_core_clk_hz) != HAL_OK) || (s_core_clk_hz == 0U)) {
        for (;;) {
        }
    }
    s_info.core_clk_hz = s_core_clk_hz;

    /* IRQ init — NVIC 优先级分组 + 各外设中断优先级（必须在中断使能前） */
    hal_irq_init();

    /* GPIO init — 配置 UART2 复用 + ADC 模拟输入引脚(AIN, 切模拟功能)。 */
    if (hal_port_init() != HAL_OK) {
        for (;;) {
        }
    }

    /* ADC init — 引脚已配好 AIN，初始化已启用的 ADC 实例。 */
#if defined(CONFIG_ADC)
    if (hal_adc_init() != HAL_OK) {
        for (;;) {
        }
    }
#endif

    /* 可降级外设分别记录结果，失败不影响其余通道。 */
#if defined(CONFIG_I2C)
    {
        hal_status_t rc = hal_i2c_start();

        s_info.i2c_rc = (uint8_t)rc;
        if (rc != HAL_OK) {
            s_info.degraded = (uint8_t)(s_info.degraded | HAL_BOOT_DEGRADED_I2C);
        }
    }
#endif
#if defined(CONFIG_SPI)
    {
        hal_status_t rc = hal_spi_start();

        s_info.spi_rc = (uint8_t)rc;
        if (rc != HAL_OK) {
            s_info.degraded = (uint8_t)(s_info.degraded | HAL_BOOT_DEGRADED_SPI);
        }
    }
#endif
#if defined(CONFIG_UART)
    {
        hal_status_t rc = hal_uart_start();

        s_info.uart_rc = (uint8_t)rc;
        if (rc != HAL_OK) {
            s_info.degraded = (uint8_t)(s_info.degraded | HAL_BOOT_DEGRADED_UART);
        }
    }
#endif
#if defined(CONFIG_PWM)
    {
        hal_status_t rc = hal_pwm_init();

        s_info.pwm_rc = (uint8_t)rc;
        if (rc != HAL_OK) {
            s_info.degraded = (uint8_t)(s_info.degraded | HAL_BOOT_DEGRADED_PWM);
        }
    }
#endif

    /* Cache init — flash 加速 cache 置于推荐配置(PFlash 可缓存 / DFlash 不可)。 */
    if (hal_cache_init() != HAL_OK) {
        for (;;) {
        }
    }

    /* DFlash init — FTFC 配置 + 基址/容量回读校验(不触碰 cache, 见 ADR-010)。 */
    if (hal_dflash_init() != HAL_OK) {
        for (;;) {
        }
    }

    return HAL_OK;
}

hal_status_t Hal_Start(void)
{
    /* Hal_Init 完成后才有可信的核心时钟。 */
    if (s_core_clk_hz == 0U) {
        return HAL_ERR_NOT_INIT;
    }

    /* CMU init — 启动时钟监测(PLL 偏差→中断), 失败不阻塞启动 */
    s_info.cmu_ok = (hal_cmu_init() == HAL_OK) ? 1U : 0U;

    /* hal_systick 1ms 时基初始化 (用实际 CORE_CLK) */
    s_info.systick_ok = (hal_systick_init(s_core_clk_hz, 1U) == 0) ? 1U : 0U;

    /* 调度器启动前没有内核 tick。裸机用独立的 DWT 检查中断是否推进。 */
#if (CFG_USE_RTOS == 0)
    s_info.tick_ok = HAL_LC_TICK_FAIL;
    if (s_info.systick_ok != 0U) {
        s_info.tick_t0 = hal_systick_ms();
        hal_systick_delay_us(HAL_LC_TICK_PROBE_US);
        s_info.tick_t1 = hal_systick_ms();
        if ((s_info.tick_t1 - s_info.tick_t0) >= HAL_LC_TICK_MIN_MS) {
            s_info.tick_ok = HAL_LC_TICK_OK;
        }
    }
#else
    s_info.tick_t0 = 0U;
    s_info.tick_t1 = 0U;
    s_info.tick_ok = HAL_LC_TICK_NA;
#endif

#if defined(CONFIG_WDG)
    {
        hal_status_t wst = hal_wdg_start();

        s_info.wdg_rc = (uint8_t)wst;
    }
#endif

    /* 启动报告挂点 —— debug 切面覆盖该弱符号即可接管 HAL 段自检输出； */
    hal_boot_report_hook(HAL_BOOT_STAGE_HAL);

    if ((s_info.systick_ok == 0U) || (s_info.tick_ok == HAL_LC_TICK_FAIL)) {
        return HAL_ERR_HARDWARE;
    }
    return HAL_OK;
}

const hal_boot_info_t *Hal_BootInfo(void)
{
    return &s_info;
}

/** @brief 启动报告钩子 —— 默认空实现（弱符号） */
__weak void hal_boot_report_hook(hal_boot_stage_t stage)
{
    (void)stage;
}

/** @brief 切面周期推进钩子 —— 默认空实现（弱符号） */
__weak void hal_aspect_task_hook(void)
{
}

/**
 * @}
 */
