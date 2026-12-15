/**
 * @file    cfg_pwm.h
 * @brief   PWM 通道配置表（CVM014x）
 *
 * @details 一条通道：PTD0 → PWMLITE0 CH0 → PAD_PWM0。
 *          ⚠ 负载尚未定义：频率 1 kHz / 占空比 50% 是**占位值**，
 *          定标前不得据此宣称"灯控已调好"。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：PWM 通道配置表声明 |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_PWM_H
#define CFG_PWM_H

#include <stdint.h>
#include "hal_fwd.h"         /* hal_pwm_ch_cfg_t — 前向声明 */

/** @brief PWM 通道配置表（定义在 cfg_pwm.c） */
extern const hal_pwm_ch_cfg_t cfg_pwm_ch[];

/** @brief 配置表项数 */
extern const uint8_t cfg_pwm_ch_cnt;

#endif /* CFG_PWM_H */
