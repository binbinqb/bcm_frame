/**
 * @file hal_pwm.h
 * @brief 同实例通道共用频率，独立设置千分比占空比。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_PWM_H
#define HAL_PWM_H

#include "hal_comm.h"
#include "hal_types.h"   /* hal_pwm_ch_cfg_t — 表元素类型（L0-3 下沉） */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_pwm PWM HAL（PWMLITE 后端）
 * @brief 灯控调光: 表驱动 + 动态占空比/频率 @{
 */

/** @brief 通道配置表(cfg_pwm.c 定义), 下标即 ch_id */
extern const hal_pwm_ch_cfg_t cfg_pwm_ch[];

/** @brief 通道配置表项数 */
extern const uint8_t cfg_pwm_ch_cnt;

/* 公共 API */

/**
 * @brief 初始化全部 PWM 通道(按 cfg_pwm 表)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功(含重复调用的幂等返回); 表为空亦成功
 * @retval HAL_ERR_NOT_INIT APB 时钟查询失败
 * @retval HAL_ERR_PARAM cfg 表项字段越界(instance/channel/pad)
 * @retval HAL_ERR_PWM_FREQ_INVALID 同实例各通道 freq_hz 不一致 / 频率超出合法域
 * @retval HAL_ERR_HARDWARE 时钟使能失败
 * @note 流程: 绑定 5 实例(复位 SIM pad 路由) → 校验表 → 时钟使能 → 模块配置(sync 模式) → 通道配置 → 使能模块。失败上抛由调用方决策。
 */
hal_status_t hal_pwm_init(void);

/**
 * @brief 设置占空比(通道级, shadow 更新, 周期边界生效无毛刺)
 * @param [in] ch_id cfg_pwm 表下标
 * @param [in] permil 占空比千分比 0~1000 (0=恒灭, 1000=常亮)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_PARAM ch_id 越界
 * @retval HAL_ERR_PWM_DUTY_INVALID permil > 1000
 */
hal_status_t hal_pwm_set_duty(uint8_t ch_id, uint16_t permil);

/**
 * @brief 读回最近一次设定的占空比(纯查询)
 * @param [in] ch_id cfg_pwm 表下标
 * @return 占空比 permil(0~1000); 未初始化/ch_id 越界返回 0
 */
uint16_t hal_pwm_get_duty(uint8_t ch_id);

/**
 * @brief 修改同一实例全部通道的频率
 * @param [in] ch_id cfg_pwm 表下标(以其所属实例为作用域)
 * @param [in] freq_hz 新频率(Hz), 合法域 1 ~ f_APB/2
 * @return @ref hal_status_t
 * @retval HAL_OK 成功: 同实例全部通道频率变为 freq_hz, 占空比比例不变
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_PARAM ch_id 越界
 * @retval HAL_ERR_PWM_FREQ_INVALID freq 超出合法域(period 越界)
 */
hal_status_t hal_pwm_set_freq(uint8_t ch_id, uint32_t freq_hz);

/**
 * @brief 查询通道当前频率(实例级, 只读)
 * @param [in] ch_id cfg_pwm 表下标
 * @param [out] freq_hz 输出频率(Hz)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_PARAM ch_id 越界 / freq_hz 空指针
 */
hal_status_t hal_pwm_get_freq(uint8_t ch_id, uint32_t *freq_hz);

/**
 * @brief 读实例 period 寄存器原始值(调试/验收对照用)
 * @param [in] ch_id cfg_pwm 表下标(以其所属实例为作用域)
 * @param [out] period PRD 寄存器值(period = f_APB / freq)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM ch_id 越界 / period 空指针
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 */
hal_status_t hal_pwm_get_period(uint8_t ch_id, uint32_t *period);

/**
 * @brief 读通道阈值寄存器原始值 THR0/THR1(调试/验收对照用)
 * @param [in] ch_id cfg_pwm 表下标
 * @param [out] thr0 阈值 0 原始值(可为 NULL)
 * @param [out] thr1 阈值 1 原始值(可为 NULL)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM ch_id 越界 / 两指针均为空
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 */
hal_status_t hal_pwm_get_threshold(uint8_t ch_id, uint32_t *thr0, uint32_t *thr1);

/**
 * @}
 */ /* end of defgroup hal_pwm */

#ifdef __cplusplus
}
#endif

#endif /* HAL_PWM_H */
