/**
 * @file hal_power.h
 * @brief PMC 模式与唤醒查询。STOP 对应内核浅睡，唤醒引脚由 PORT 配置。
 * @author  binbina
 * @version V1.0.2
 * @ingroup hal_power
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_POWER_H
#define HAL_POWER_H

#include "hal_comm.h"

/**
 * @defgroup hal_power 低功耗 HAL 接口层
 * @brief PMC 模式切换 + 唤醒源查询 @{
 */

/** @brief 低功耗模式（语义与 SDK 一一对应，见power/readme.md） */
typedef enum {
    HAL_POWER_MODE_RUN     = 0,  /**< 运行（仅用于查询/复位语义，`enter` 不消费）*/
    HAL_POWER_MODE_STOP    = 1,  /**< SDK STOP = Cortex-M Sleep：内核停、外设继续 */
    HAL_POWER_MODE_STANDBY = 2   /**< SDK STANDBY（CPU 保持）：`SLEEPDEEP=1` + 关 PLL/SOSC。
                                  *   ⚠ 唤醒后需重配时钟 —— 本版**未启用**（见 hal_power_cvm014x.c）*/
} hal_power_mode_t;

/**
 * @brief 唤醒源（与 `PMC->WKSRC` 的位一一对应；`HAL_POWER_WAKE_NONE` = 无标志）
 * @note 按端口而非按引脚，见power/readme.md。
 */
typedef enum {
    HAL_POWER_WAKE_NONE   = -1,  /**< 无唤醒源标志（清过之后、或非唤醒复位）*/
    HAL_POWER_WAKE_PORTA  = 0,   /**< PORTA 引脚唤醒（本板按键 BTN1/2/3 在此）*/
    HAL_POWER_WAKE_PORTB  = 1,   /**< PORTB 引脚唤醒 */
    HAL_POWER_WAKE_PORTC  = 2,   /**< PORTC 引脚唤醒 */
    HAL_POWER_WAKE_PORTD  = 3,   /**< PORTD 引脚唤醒 */
    HAL_POWER_WAKE_PORTE  = 4,   /**< PORTE 引脚唤醒 */
    HAL_POWER_WAKE_RSTPIN = 5,   /**< 复位引脚 */
    HAL_POWER_WAKE_RTC    = 6,   /**< RTC */
    HAL_POWER_WAKE_LPIT   = 7,   /**< LPIT */
    HAL_POWER_WAKE_LPTMR  = 8,   /**< LPTMR（休眠计时用，`hal_lptmr` 尚未落地）*/
    HAL_POWER_WAKE_CMP    = 9    /**< CMP 比较器 */
} hal_power_wake_src_t;

/**
 * @brief 初始化 PMC（幂等；必须在使用其它 API 之前调用）
 * @return @ref hal_status_t ：HAL_OK 成功
 * @note 清一次唤醒标志，使首次 `hal_power_wake_source()` 的读数是"本次"的。
 */
hal_status_t hal_power_init(void);

/**
 * @brief 进入低功耗模式并在被唤醒后返回
 * @param [in] mode 目标模式（@ref HAL_POWER_MODE_STOP 本版支持）
 * @return @ref hal_status_t
 * @retval HAL_OK 正常进入并已被唤醒
 * @retval HAL_ERR_PARAM mode 非法 / 未初始化
 * @retval HAL_ERR_NOT_SUPPORTED 该模式本版未启用（如 STANDBY）
 * @pre 调用方必须先做两件事，本函数不会替它做（见 power/readme.md）： ① 用 `hal_port_wake_*` 配好要生效的唤醒引脚； ② 用各模块的 `*_irq_suspend()` 静默掉"不该把 CPU 叫醒"的中断源。
 * @note 内部先清唤醒标志再睡 ⇒ 返回后 `hal_power_wake_source()` 读到的 一定是本次的唤醒源（否则可能是上一次的残留）。
 * @warning 本函数在任务上下文调用会把该任务连同节拍一起冻住（时基不推进）。 这是本版刻意的取舍，见power/readme.md。
 */
hal_status_t hal_power_enter(hal_power_mode_t mode);

/**
 * @brief 读唤醒源（`PMC->WKSRC` 中被硬件置位的那个）
 * @return @ref hal_power_wake_src_t ；无标志返回 @ref HAL_POWER_WAKE_NONE
 * @note `WKSRC` 不清不会变 ⇒ 判据里应当"先清、再睡、再读"，否则区分不出 "本次是谁唤醒的"。多个源同时置位时返回位号最大的那个（SDK 同语义）。
 */
hal_power_wake_src_t hal_power_wake_source(void);

/** @brief 清全部唤醒源标志（`WKSRC` 的 bit0..bit9：PORTA~PORTE / RST / RTC / LPIT / LPTMR / CMP） */
void hal_power_wake_clear(void);

/** @brief 清模式历史位（`STOP_ST_FLG` / `STBY_ST_FLG`） */
void hal_power_mode_history_clear(void);

/**
 * @brief 读 `PMC->WKSRC` 原始值（判据用，不做任何解释）
 * @return `WKSRC` 寄存器的原始 32 位值
 */
uint32_t hal_power_wksrc_raw(void);

/**
 * @brief 本芯片是否曾经进入过 STOP 模式（`WKSRC.STOP_ST_FLG`）
 * @return true=进过；false=未进过（或已被 @ref hal_power_mode_history_clear 清掉）
 */
bool hal_power_entered_stop(void);

/**
 * @brief 本芯片是否曾经进入过 STANDBY 模式（`WKSRC.STBY_ST_FLG`）
 * @return true=进过；false=未进过
 */
bool hal_power_entered_standby(void);

/**
 * @}
 */ /* end of defgroup hal_power */

#endif /* HAL_POWER_H */
