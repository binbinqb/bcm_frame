/**
 * @version V1.0.1
 * @file    hal_pwm_cvm014x.c
 * @brief   CVM014x PWMLITE 平台适配层 — 5 实例统一绑定 + 阈值/周期原语
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_pwm.h"
#include "pwmlite/pwmlite_drv.h"
#include "pwmlite_reg.h"
#include "drivers/cpu/cva/CVM014x.h"

#define HAL_PWM_INST_CNT  (5U)                  /**< PWMLITE 实例数 */
#define HAL_PWM_CH_CNT    (PWMLITE_CHANNEL_NUM) /**< 每实例通道数(8) */

/** @brief 实例寄存器基址表(与 HAL_CLOCK_PWMLITE0~4 顺序一致) */
static PwmLiteDrvType s_drv[HAL_PWM_INST_CNT];

/** @brief 实例绑定完成标志(0=未绑定) */
static uint8_t s_bind_done;

/* 供框架层(hal_pwm.c)调用的内部原语(不进 hal_pwm.h) */
hal_status_t hal_pwm_cvm014x_init(void);
void         hal_pwm_cvm014x_module_cfg(uint8_t inst, uint32_t period);
void         hal_pwm_cvm014x_ch_cfg(uint8_t inst, uint8_t ch, uint8_t pad,
                                    uint16_t permil, uint32_t period);
void         hal_pwm_cvm014x_enable(uint8_t inst);
void         hal_pwm_cvm014x_duty_write(uint8_t inst, uint8_t ch,
                                        uint16_t permil, uint32_t period);
void         hal_pwm_cvm014x_prd_write(uint8_t inst, uint32_t period);
hal_status_t hal_pwm_cvm014x_prd_get(uint8_t inst, uint32_t *period);
void         hal_pwm_cvm014x_sync_trig(uint8_t inst);
hal_status_t hal_pwm_cvm014x_thr_get(uint8_t inst, uint8_t ch,
                                     uint32_t *thr0, uint32_t *thr1);

/**
 * @brief 绑定 5 个 PWMLITE 实例(幂等)
 * @return @ref hal_status_t 恒为 HAL_OK(绑定无失败路径)
 */
hal_status_t hal_pwm_cvm014x_init(void)
{
    if (s_bind_done == 0U)
    {
        static PwmLiteRegType *const reg_map[HAL_PWM_INST_CNT] =
        {
            PWMLITE0, PWMLITE1, PWMLITE2, PWMLITE3, PWMLITE4
        };
        uint8_t i;

        for (i = 0U; i < HAL_PWM_INST_CNT; i++)
        {
            PwmLiteDrv_Init(&s_drv[i], reg_map[i], SIM);
        }
        s_bind_done = 1U;
    }
    return HAL_OK;
}

/**
 * @brief 实例级模块配置: 先关模块, 写周期与 sync 模式
 * @param [in] inst 实例号 0~4
 * @param [in] period 计数周期(period = f_APB / freq_hz, 须 ≥2)
 */
void hal_pwm_cvm014x_module_cfg(uint8_t inst, uint32_t period)
{
    PwmLiteDrv_ModuleConfigType mc;

    PwmLiteDrv_GetDefaultModuleConfig(&mc);
    mc.period   = period;
    mc.syncType = PWMLITEDRV_SYNC_AT_PERIOD;    /* shadow: 周期边界生效 */
    PwmLiteDrv_ModuleConfig(&s_drv[inst], &mc);
}

/**
 * @brief 通道配置: pad 路由 + 阈值行为 + 初始占空比
 * @param [in] inst 实例号 0~4
 * @param [in] ch 实例内通道 0~7
 * @param [in] pad 输出 pad(PWMLITEDRV_MUX_PAD_PWM0~7)
 * @param [in] permil 初始占空比 0~1000
 * @param [in] period 当前实例周期(换算阈值用)
 */
void hal_pwm_cvm014x_ch_cfg(uint8_t inst, uint8_t ch, uint8_t pad,
                            uint16_t permil, uint32_t period)
{
    PwmLiteDrv_OutputMux(&s_drv[inst],
                         (PwmLiteDrv_PwmMuxChannelType)
                             (PWMLITEDRV_MUX_PWM0_CH0 + ((uint32_t)inst * 8U)
                              + (uint32_t)ch),
                         (PwmLiteDrv_PwmMuxPadNumType)pad);

    PwmLiteReg_SetChCtrl0(s_drv[inst].pwmLiteReg, ch,
                          (uint8_t)PWMLITEDRV_HIGH_AT_REACH);
    PwmLiteReg_SetChCtrl1(s_drv[inst].pwmLiteReg, ch,
                          (uint8_t)PWMLITEDRV_LOW_AT_REACH);

    hal_pwm_cvm014x_duty_write(inst, ch, permil, period);
}

/** @brief 使能实例模块(计数开始) */
void hal_pwm_cvm014x_enable(uint8_t inst)
{
    PwmLiteDrv_EnableModule(&s_drv[inst]);
}

/**
 * @brief 写通道占空比(缓冲写入, 不触发)
 * @param [in] inst 实例号 0~4
 * @param [in] ch 实例内通道 0~7
 * @param [in] permil 占空比 0~1000(边界特判见文件头)
 * @param [in] period 当前实例周期
 * @note 仅写寄存器; 由调用方决定何时 sync_trig 统一生效。
 */
void hal_pwm_cvm014x_duty_write(uint8_t inst, uint8_t ch,
                                uint16_t permil, uint32_t period)
{
    uint32_t t0 = 1U;
    uint32_t t1;

    if (permil == 0U)
    {
        t1 = 1U;                                        /* 恒低 */
    }
    else if (permil >= 1000U)
    {
        t1 = period + 1U;                               /* 恒高 */
    }
    else
    {
        /* uint64 中间量: period 最大 0xFFFFFFFE 时避免 32 位溢出 */
        t1 = (uint32_t)(((uint64_t)period * (uint64_t)permil) / 1000U) + 1U;
    }

    PwmLiteReg_SetChThr0(s_drv[inst].pwmLiteReg, ch, t0);
    PwmLiteReg_SetChThr1(s_drv[inst].pwmLiteReg, ch, t1);
}

/**
 * @brief 写实例周期(缓冲写入, 不触发)
 * @note PRD 为实例级: 本写入影响同实例全部通道, 框架层负责先重算各通道阈值。
 */
void hal_pwm_cvm014x_prd_write(uint8_t inst, uint32_t period)
{
    PwmLiteReg_SetPrdPeriod(s_drv[inst].pwmLiteReg, period);
}

/**
 * @brief 读实例周期原始值(调试/验收)
 * @return HAL_OK; inst 越界/空指针返回 HAL_ERR_PARAM
 */
hal_status_t hal_pwm_cvm014x_prd_get(uint8_t inst, uint32_t *period)
{
    if ((inst >= HAL_PWM_INST_CNT) || (period == NULL))
    {
        return HAL_ERR_PARAM;
    }
    *period = PwmLiteReg_GetPrdPeriod(s_drv[inst].pwmLiteReg);
    return HAL_OK;
}

/** @brief 触发 sync: 全部缓冲写入在下一个周期边界统一生效 */
void hal_pwm_cvm014x_sync_trig(uint8_t inst)
{
    PwmLiteDrv_TrigSync(&s_drv[inst]);
}

/**
 * @brief 读通道阈值原始值(调试/验收)
 * @return HAL_OK; inst/ch 越界返回 HAL_ERR_PARAM
 */
hal_status_t hal_pwm_cvm014x_thr_get(uint8_t inst, uint8_t ch,
                                     uint32_t *thr0, uint32_t *thr1)
{
    if ((inst >= HAL_PWM_INST_CNT) || (ch >= HAL_PWM_CH_CNT) ||
        (thr0 == NULL) || (thr1 == NULL))
    {
        return HAL_ERR_PARAM;
    }

    *thr0 = PwmLiteReg_GetChThr0(s_drv[inst].pwmLiteReg, ch);
    *thr1 = PwmLiteReg_GetChThr1(s_drv[inst].pwmLiteReg, ch);
    return HAL_OK;
}
