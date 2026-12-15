/**
 * @file    cfg_pwm.c
 * @brief   PWM 通道配置表实现（纯数据，零逻辑）
 *
 * @warning 空表语义是 `cnt = 0`，**不能**用 freq_hz=0 的哑元占位：
 *          hal_pwm_init 对 `freq_hz == 0` 判 HAL_ERR_PWM_FREQ_INVALID。
 *
 * @author  binbina
 * @version 1.0.1
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：PWM 通道表（PTD0/PWMLITE0，1 kHz/50% 占位值） |
 * | V1.0.1 | 2026-10-29 | binbina | 表项改命名初始化：位置初始化在加字段时会静默错位（值落到类型不同的字段上，编译器不报错），命名初始化让漏填字段自动为 0、加字段不影响既有行 |
 *
 * @ingroup cfg_periph
 */

#include "periph/cfg_pwm.h"
#include "hal_types.h"      /* hal_pwm_ch_cfg_t — 表元素类型 */

const hal_pwm_ch_cfg_t cfg_pwm_ch[] = {
    /* inst ch pad  freq_hz  duty_permil  name */
    {   /* PAD_PWM0 = PTD0 */
        .instance  = 0U,
        .channel   = 0U,
        .pad       = 0U,
        .freq_hz   = 1000U,
        .duty_init = 500U,
        .name      = "PWM_DEMO0",
    },
};

const uint8_t cfg_pwm_ch_cnt =
    (uint8_t)(sizeof(cfg_pwm_ch) / sizeof(cfg_pwm_ch[0]));
