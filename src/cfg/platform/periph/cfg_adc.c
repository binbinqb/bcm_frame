/**
 * @file    cfg_adc.c
 * @brief   ADC 物理通道配置表实现（纯数据，零逻辑）
 *
 * @details `channel_phys` 是写入 ADCH 的**物理**通道号，
 *          与 `cfg_port.c` 里同名引脚的模拟功能配置一一对应。
 *
 * @note    表大小由 @ref CFG_ADC_COUNT 固定，故这里不写"表项数 == COUNT"的
 *          断言（显式大小时 `sizeof` 恒等于 COUNT，断言恒真 = 假守护）。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：ADC 通道表（电池电压 + 两路电位计） |
 *
 * @ingroup cfg_periph
 */

#include <stddef.h>

#include "periph/cfg_adc.h"
#include "hal_types.h"      /* hal_adc_ch_t — 表元素类型 */

const hal_adc_ch_t cfg_adc[CFG_ADC_COUNT] = {
    /* ADC0 外部通道 SE13（PTC15）—— 电池电压分压 */
    [CFG_ADC0_SE13] = {
        .instance     = 0U,
        .channel_phys = 0x0DU,       /* ADCDRV_INCHN_EXT13 = ADC0_SE13 */
        .vref         = CFG_ADC_VREF,
        .name         = "ADC0_SE13",
    },
    /* ADC0 外部通道 SE12（PTC14）—— 电位计 1 */
    [CFG_ADC0_SE12] = {
        .instance     = 0U,
        .channel_phys = 0x0CU,       /* ADCDRV_INCHN_EXT12 = ADC0_SE12 */
        .vref         = CFG_ADC_VREF,
        .name         = "ADC0_SE12",
    },
    /* ADC1 外部通道 SE2（PTD2）—— 电位计 2 */
    [CFG_ADC1_SE2] = {
        .instance     = 1U,
        .channel_phys = 0x02U,       /* ADCDRV_INCHN_EXT2 = ADC1_SE2 */
        .vref         = CFG_ADC_VREF,
        .name         = "ADC1_SE2",
    },
};
