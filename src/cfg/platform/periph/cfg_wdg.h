/**
 * @file    cfg_wdg.h
 * @brief   看门狗配置表（CVM014x）
 *
 * @details 本表只登记**已确认可用**的看门狗：
 *          内部 WDG（LPO 500 Hz、1000 ms 超时、500 ms 喂狗）。
 *
 *          ⚠ 外部电平看门狗**未登记**：其喂狗脚在原 pinmux 表里自述
 *            "TODO: 引脚待原理图确认，暂用 PTE15 占位"。按「不猜引脚」原则，
 *            `cfg_port.c` 不注册该脚，本表也就不登记该路 ——
 *            登记了却没有引脚句柄等于制造"配了但不喂"的假象。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：看门狗配置表声明 |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_WDG_H
#define CFG_WDG_H

#include <stdint.h>
#include "hal_fwd.h"         /* hal_wdg_cfg_t — 前向声明 */

/** @brief 看门狗配置表（定义在 cfg_wdg.c） */
extern const hal_wdg_cfg_t cfg_wdg_list[];

/** @brief 配置表项数 */
extern const uint8_t cfg_wdg_count;

#endif /* CFG_WDG_H */
