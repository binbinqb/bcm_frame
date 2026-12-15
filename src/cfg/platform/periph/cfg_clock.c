/**
 * @file    cfg_clock.c
 * @brief   板级时钟配置表（唯一真源）
 *
 * @details 外部晶振 16 MHz，PLL 120 MHz，APB 60 MHz。
 *          - UART/SPI/I2C 源 = PLL_DIV2 (60 MHz)
 *          - ADC 源 = PLL/4 = 30 MHz（官方例程 adc_pdb_trigger 同值）
 *          - 其余为门控类（源填 NONE，div 填 1）
 *
 *          条目顺序无关：hal_clock_cfg_apply() 先应用 SCG 分频器（先建源），
 *          再应用外设条目。
 *
 * @section CFG_CLOCK_TRIM 按实例裁剪
 *          每个外设实例条目受对应 CONFIG_* 保护：
 *          - 实例关掉 ⇒ 该行不编入 ⇒ 该外设时钟不被使能（省电，且不再写寄存器）。
 *          - SCG 分频器条目（PLL_DIV2）恒在：通信外设在用就必需，且它只是"建源"，
 *            不使能任何门控。
 *          - PORT 时钟恒在：GPIO 是底座能力（BASE_PORT），关掉会让引脚复用失效。
 *
 * @note    本文件属**硬件事实表**，不随软件功能变化；改时钟树属于另一个需要
 *          完整回归的特性（时基、波特率、采样率全部受影响）。
 * @warning 遵守 MISRA C:2012 Required 规则。
 *
 * @author  binbina
 * @version 1.0.1
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：时钟门控表，条目随 CONFIG_* 模块/实例开关裁剪 |
 * | V1.0.1 | 2026-10-29 | binbina | 表项改命名初始化：位置初始化在加字段时会静默错位（值落到类型不同的字段上，编译器不报错），命名初始化让漏填字段自动为 0、加字段不影响既有行 |
 *
 * @ingroup cfg_periph
 */

#include "periph/cfg_clock.h"
#include "hal_clock.h"      /* hal_clock_cfg_item_t 完整定义 */
#include "autoconf.h"

const hal_clock_cfg_item_t hal_clock_cfg[] =
{
    /* ── SCG 分频器（外设时钟源，依赖根）──────────────────────────
     * PLL_DIV2 只是节点名，实际分频由 div 决定：div=2 → 120M/2 = 60M
     * @note div=2=60M（UART 波特率按此计算），不可改 div=1 */
    { .name = HAL_CLOCK_PLL_DIV2,    .source = HAL_CLOCK_SRC_PLL,       .div = 2U, .enable = true },

#if defined(CONFIG_UART_0)
    { .name = HAL_CLOCK_UART0,       .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif
#if defined(CONFIG_UART_1)
    { .name = HAL_CLOCK_UART1,       .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif
#if defined(CONFIG_UART_2)
    { .name = HAL_CLOCK_UART2,       .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif
#if defined(CONFIG_UART_3)
    { .name = HAL_CLOCK_UART3,       .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif

#if defined(CONFIG_SPI_0)
    { .name = HAL_CLOCK_SPI0,        .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif
#if defined(CONFIG_SPI_1)
    { .name = HAL_CLOCK_SPI1,        .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif
#if defined(CONFIG_SPI_2)
    { .name = HAL_CLOCK_SPI2,        .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif

#if defined(CONFIG_I2C)
    { .name = HAL_CLOCK_I2C,         .source = HAL_CLOCK_SRC_PLL_DIV2,  .div = 1U, .enable = true },
#endif

    /* ── ADC（PLL 120MHz / 4 = 30 MHz）
     *    注: ADC 12bit 采样率 2MSps 需 30MHz 时钟，60MHz 超规格 */
#if defined(CONFIG_ADC)
    /* 模块级开关：ADC0/ADC1 两个实例的时钟一起使能（框架层同时初始化两实例） */
    { .name = HAL_CLOCK_ADC0,        .source = HAL_CLOCK_SRC_PLL,       .div = 4U, .enable = true },
    { .name = HAL_CLOCK_ADC1,        .source = HAL_CLOCK_SRC_PLL,       .div = 4U, .enable = true },
#endif


    /* ── 仅门控类 ──────────────────────────────────────────────
     * PORT 时钟不依赖复位默认值，显式开启（官方例程同做法） */
    { .name = HAL_CLOCK_PORTA,       .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
    { .name = HAL_CLOCK_PORTB,       .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
    { .name = HAL_CLOCK_PORTC,       .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
    { .name = HAL_CLOCK_PORTD,       .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
    { .name = HAL_CLOCK_PORTE,       .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },

    /* CMU 时钟监测单元（hal_cmu 使用，底座常开） */
    { .name = HAL_CLOCK_CMU_PLL,     .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
    { .name = HAL_CLOCK_CMU_FIRC,    .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
    { .name = HAL_CLOCK_CMU_SOSC,    .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },

    /* FLEXCAN / WDG 的时钟门控不在本表：由各自适配层在 init 内使能
     *（hal_can*_cvm014x.c / hal_wdg_cvm014x.c），本表只登记"需要源/分频"的条目。 */

#if defined(CONFIG_PWM)
    { .name = HAL_CLOCK_PWMLITE0,    .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
    { .name = HAL_CLOCK_PWMLITE1,    .source = HAL_CLOCK_SRC_NONE,      .div = 1U, .enable = true },
#endif
};

const uint16_t hal_clock_cfg_num =
    (uint16_t)(sizeof(hal_clock_cfg) / sizeof(hal_clock_cfg[0]));
