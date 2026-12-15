/**
 * @file    cfg_adc.h
 * @brief   ADC 物理通道配置表（CVM014x）
 *
 * @details 粒度是「MCU 上用到的一个 ADC 输入通道」，不是「一条业务信号」。
 *          通道分配取自项目既有 pinmux 表（`pin_mux.xlsx`）：
 *          | 枚举 | 引脚 | 用途 |
 *          |---|---|---|
 *          | CFG_ADC0_SE13 | PTC15 | IAN_VBAT 电池电压采样（分压 0.23） |
 *          | CFG_ADC0_SE12 | PTC14 | AN_POT_1 电位计 1 |
 *          | CFG_ADC1_SE2  | PTD2  | AN_POT_2 电位计 2 |
 *
 * @note    按**模块级**开关：本表带固定大小的通道枚举，按实例裁剪要先改生成区，
 *          超出「只加裁剪必要条件」的范围（见 WB-06-ADC 交付记录）。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：ADC 物理通道配置表声明（模块级开关） |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_ADC_H
#define CFG_ADC_H

#include <stdint.h>

#include "hal_fwd.h"          /* hal_adc_ch_t — 前向声明 */

/** @brief ADC 参考电压(V)：VREFH 接 5V 基准，全通道一致 */
#define CFG_ADC_VREF        (5.0f)

/** @brief ADC 物理通道枚举（表下标，勿改顺序） */
typedef enum {
    CFG_ADC0_SE13,  /**< ADC0 外部通道 SE13，电池电压分压输入 */
    CFG_ADC0_SE12,  /**< ADC0 外部通道 SE12，电位计 1 */
    CFG_ADC1_SE2,   /**< ADC1 外部通道 SE2， 电位计 2 */
    CFG_ADC_COUNT   /**< 通道条目数 */
} cfg_adc_ch_e;

/** @brief ADC 物理通道配置表（定义在 cfg_adc.c） */
extern const hal_adc_ch_t cfg_adc[CFG_ADC_COUNT];

/** @brief 取第 idx 个 ADC 物理通道描述符指针 */
#define CFG_ADC_CH(idx)  (&cfg_adc[(idx)])

#endif /* CFG_ADC_H */
