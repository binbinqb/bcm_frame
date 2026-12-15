/**
 * @file    cfg_cmu.h
 * @brief   CMU 时钟监测配置表声明（纯数据，零逻辑）
 *
 * @details 定义在 cfg_cmu.c，本文件只做 extern 声明。hal_cmu_init() 遍历应用本表。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：CMU 时钟监测配置表声明 |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_CMU_H
#define CFG_CMU_H

#include <stdint.h>
#include "hal_fwd.h"          /* hal_cmu_cfg_item_t — 前向声明 */

/** @brief CMU 监测配置表（定义在 cfg_cmu.c） */
extern const hal_cmu_cfg_item_t hal_cmu_cfg[];

/** @brief 配置表项数 */
extern const uint16_t hal_cmu_cfg_num;

#endif /* CFG_CMU_H */
