/**
 * @version V1.0.1
 * @file    hal_adc.c
 * @brief   ADC 抽象层: 实例分发 + 纯换算(不含 mux, 不含业务换算)
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_adc.h"

/* 平台适配层内部接口(仅本层/适配层使用, 不进 hal_adc.h) */
hal_status_t hal_adc0_cvm014x_init(void);
hal_status_t hal_adc0_cvm014x_read_raw(uint8_t phys_ch, uint16_t *raw);

hal_status_t hal_adc1_cvm014x_init(void);
hal_status_t hal_adc1_cvm014x_read_raw(uint8_t phys_ch, uint16_t *raw);

/**
 * @brief 初始化两个 ADC 实例
 * @return @ref hal_status_t, ADC0 失败即返回(ADC1 不再初始化)
 * @retval HAL_OK 两实例均成功
 * @retval HAL_ERR_HARDWARE 时钟使能失败
 */
hal_status_t hal_adc_init(void)
{
    hal_status_t rc = hal_adc0_cvm014x_init();

    if (rc != HAL_OK) {
        return rc;
    }
    return hal_adc1_cvm014x_init();
}

/**
 * @brief 按实例分发到底层硬件读
 * @param [in] instance ADC 实例号(0/1)
 * @param [in] phys_ch 物理输入通道号(写入 ADCH)
 * @param [out] raw 12-bit 原始值
 * @return @ref hal_status_t
 * @retval HAL_ERR_PARAM instance 非法 / raw 空指针
 */
hal_status_t hal_adc_read_raw(uint8_t instance, uint8_t phys_ch, uint16_t *raw)
{
    if (raw == NULL) {
        return HAL_ERR_PARAM;
    }
    if (instance == 0U) {
        return hal_adc0_cvm014x_read_raw(phys_ch, raw);
    }
    if (instance == 1U) {
        return hal_adc1_cvm014x_read_raw(phys_ch, raw);
    }
    return HAL_ERR_PARAM;
}

/**
 * @brief raw → 引脚电压 (纯计算, 平台无关)
 * @param [in] raw 12-bit 原始值
 * @param [in] vref 参考电压(V)
 * @return 引脚电压(V)
 */
float hal_adc_raw_to_volt(uint16_t raw, float vref)
{
    return (float)raw * vref / 4096.0f;
}

/**
 * @brief raw → 引脚电压 mV(整数)
 * @param [in] raw 12-bit 原始值
 * @param [in] vref 参考电压(V)
 * @return 引脚电压(mV), 四舍五入
 */
uint32_t hal_adc_raw_to_mv(uint16_t raw, float vref)
{
    return (uint32_t)((((float)raw * vref * 1000.0f) / 4096.0f) + 0.5f);
}
