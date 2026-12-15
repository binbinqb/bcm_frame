/**
 * @file    hal_power_cvm014x.c
 * @brief   低功耗 HAL 平台实现（CVM014x / PMC）—— 提供 hal_power.h 的接口
 * @author  binbina
 * @version 1.0.1
 * @ingroup hal_power
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_power.h"
#include "drivers/power/power_drv.h"
#include "reg/pmc_reg.h"
#include "drivers/cpu/cva/CVM014x.h"

/** @brief PowerDrv 对象（本模块独占） */
static PowerDrvType s_pwr;
/** @brief 初始化完成标志（幂等） */
static bool         s_inited;

/**
 * @brief SDK 唤醒源枚举 → HAL 唤醒源枚举（显式映射）
 * @param f SDK 标志
 * @return 对应 HAL 枚举；未知值返回 @ref HAL_POWER_WAKE_NONE
 * @note 刻意不依赖"两边枚举值恰好相同"：SDK 换版本时若调整了顺序， 依赖数值相同会静默错位（唤醒源报成另一个端口，最坏情况看起来"完全正常"）。
 */
static hal_power_wake_src_t to_hal_wake(PowerDrvWakeupFlagType f)
{
    hal_power_wake_src_t r;

    switch (f) {
    case POWERDRV_PORTA_WU:  r = HAL_POWER_WAKE_PORTA;  break;
    case POWERDRV_PORTB_WU:  r = HAL_POWER_WAKE_PORTB;  break;
    case POWERDRV_PORTC_WU:  r = HAL_POWER_WAKE_PORTC;  break;
    case POWERDRV_PORTD_WU:  r = HAL_POWER_WAKE_PORTD;  break;
    case POWERDRV_PORTE_WU:  r = HAL_POWER_WAKE_PORTE;  break;
    case POWERDRV_RSTPIN_WU: r = HAL_POWER_WAKE_RSTPIN; break;
    case POWERDRV_RTC_WU:    r = HAL_POWER_WAKE_RTC;    break;
    case POWERDRV_LPIT_WU:   r = HAL_POWER_WAKE_LPIT;   break;
    case POWERDRV_LPTMR_WU:  r = HAL_POWER_WAKE_LPTMR;  break;
    case POWERDRV_CMP_WU:    r = HAL_POWER_WAKE_CMP;    break;
    case POWERDRV_NO_WU:
    default:                 r = HAL_POWER_WAKE_NONE;   break;
    }
    return r;
}

/** @brief 初始化 PMC（接口与语义见 hal_power.h） */
hal_status_t hal_power_init(void)
{
    if (s_inited) {
        return HAL_OK;          /* 幂等 */
    }
    PowerDrv_Init(&s_pwr, PMC, ACG);
    PowerDrv_ClrAllWakupFlags(&s_pwr);   /* 让首次读到的唤醒源是"本次"的 */
    s_inited = true;
    return HAL_OK;
}

/** @brief 进入低功耗并在唤醒后返回（接口与前置条件见 hal_power.h） */
hal_status_t hal_power_enter(hal_power_mode_t mode)
{
    if (!s_inited) {
        return HAL_ERR_PARAM;
    }
    if (mode == HAL_POWER_MODE_RUN) {
        return HAL_OK;                       /* 已是运行态，无需动作 */
    }
    if (mode == HAL_POWER_MODE_STANDBY) {
        return HAL_ERR_NOT_SUPPORTED;        /* 见文件头 HAL_POWER_STANDBY_OFF */
    }
    if (mode != HAL_POWER_MODE_STOP) {
        return HAL_ERR_PARAM;
    }

    /* 先清唤醒源标志再睡：`WKSRC` 置位后**不会自动清**（跨复位都可能残留）， */
    PowerDrv_ClrAllWakupFlags(&s_pwr);

    /* SDK 内部：Unlock → Lock → SCB->SCR &= ~SLEEPDEEP → __WFI()；返回即已唤醒 */
    PowerDrv_SetPowerMode(&s_pwr, POWERDRV_POWER_MODE_STOP);
    return HAL_OK;
}

/** @brief 读唤醒源（接口与语义见 hal_power.h） */
hal_power_wake_src_t hal_power_wake_source(void)
{
    if (!s_inited) {
        return HAL_POWER_WAKE_NONE;
    }
    return to_hal_wake(PowerDrv_GetWakeupSource(&s_pwr));
}

/** @brief 清唤醒源标志（bit0..bit9；不动模式历史位，见 hal_power.h） */
void hal_power_wake_clear(void)
{
    if (s_inited) {
        PowerDrv_ClrAllWakupFlags(&s_pwr);
    }
}

/** @brief 清模式历史位（STOP_ST_FLG / STBY_ST_FLG） */
void hal_power_mode_history_clear(void)
{
    if (s_inited) {
        PowerDrv_ClrPreviousPmcMode(&s_pwr);
    }
}

/** @brief 读 WKSRC 原始值（判据用，不做任何解释；见 hal_power.h） */
uint32_t hal_power_wksrc_raw(void)
{
    return s_inited ? (uint32_t)s_pwr.pmcReg->WKSRC : 0U;
}

/** @brief 是否曾经进入过 STOP（`WKSRC.STOP_ST_FLG`，硬件写下的历史） */
bool hal_power_entered_stop(void)
{
    return s_inited && (PmcReg_GetWkSrcStopStFlg(s_pwr.pmcReg) != 0U);
}

/** @brief 是否曾经进入过 STANDBY（`WKSRC.STBY_ST_FLG`） */
bool hal_power_entered_standby(void)
{
    return s_inited && (PmcReg_GetWkSrcStbyStFlg(s_pwr.pmcReg) != 0U);
}

/**
 * @}
 */
