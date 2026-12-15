/**
 * @file hal_adc.h
 * @brief ADC 物理通道采样及引脚电压换算。外部复用和分压由调用方处理。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_ADC_H
#define HAL_ADC_H

#include "hal_comm.h"
#include "hal_types.h"   /* hal_adc_ch_t — 表元素类型（L0-3 下沉） */

#ifdef __cplusplus
extern "C" {
#endif

/* 公共 API */

/**
 * @brief 初始化所有 ADC 实例(配置软件触发, 关闭全部转换通道)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功(含重复调用的幂等返回)
 * @retval HAL_ERR_HARDWARE 时钟使能失败
 */
hal_status_t hal_adc_init(void);

/**
 * @brief 底层硬件读: instance + 物理通道 → raw(启动一次转换并轮询完成)
 * @param [in] instance ADC 实例号(0/1)
 * @param [out] raw 12-bit 原始值(0..4095)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM instance 非法 / raw 空指针
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_ADC_CH_INVALID 通道号非法(含 0x1F 通道关闭)
 * @retval HAL_ERR_ADC_CONV_TIMEOUT 等待转换完成超时(时钟/配置异常)
 * @note CVM014x: 阻塞式 —— 内部启动一次转换并轮询转换完成标志, 转换时间在微秒量级(ADC 时钟 30MHz), 超时上限见平台适配层。
 */
hal_status_t hal_adc_read_raw(uint8_t instance, uint8_t phys_ch, uint16_t *raw);

/**
 * @brief raw → 引脚电压 (纯计算, 平台无关)
 * @param [in] raw 12-bit 原始值
 * @param [in] vref 参考电压(V)
 * @return 引脚电压(V)
 * @note 本接口只做到"引脚电压", 不含任何分压还原 —— 分压是板级业务电路, 由 ain 绑定层的 .gain 承担。
 */
float hal_adc_raw_to_volt(uint16_t raw, float vref);

/**
 * @brief raw → 引脚电压 (纯计算, 平台无关, 整数毫伏)
 * @param [in] raw 12-bit 原始值
 * @param [in] vref 参考电压(V, 如 5.0f —— 不是 5000)
 * @return 引脚电压(mV)
 */
uint32_t hal_adc_raw_to_mv(uint16_t raw, float vref);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ADC_H */
