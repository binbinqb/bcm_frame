/**
 * @file    cfg_clock.h
 * @brief   时钟配置表声明（纯数据，零逻辑）
 *
 * @details 定义在 cfg_clock.c，本文件只做 extern 声明。
 *          外设时钟源/分频集中在此配置，hal_clock_cfg_apply() 遍历应用。
 *
 * @note    本表属**硬件事实**（时钟树 + 芯片手册），不是"选择"——
 *          所以它不放进 Kconfig，Kconfig 只管"要不要这个实例"。
 *          表项按实例裁剪：实例关掉的时钟不再被使能（省电 + 少一项运行期操作）。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：时钟门控配置表声明（纯数据，零逻辑） |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_CLOCK_H
#define CFG_CLOCK_H

#include <stdint.h>
#include "hal_fwd.h"        /* hal_clock_cfg_item_t — 前向声明 */

/** @brief 外设时钟配置表（定义在 cfg_clock.c） */
extern const hal_clock_cfg_item_t hal_clock_cfg[];

/** @brief 配置表项数 */
extern const uint16_t hal_clock_cfg_num;

#endif /* CFG_CLOCK_H */
