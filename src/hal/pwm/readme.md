# 脉宽调制

[返回 HAL](../readme.md)

初始化先核对实例、通道和引脚。同实例共享频率，调频会改变该实例全部通道，保留各自占空比。

## 函数速查

[hal_pwm.h](../include/hal_pwm.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_pwm_init(void)</code> | 初始化全部 PWM 通道(按 cfg_pwm 表) |
| <code>hal_status_t hal_pwm_set_duty(uint8_t ch_id, uint16_t permil)</code> | 设置占空比(通道级, shadow 更新, 周期边界生效无毛刺) |
| <code>uint16_t hal_pwm_get_duty(uint8_t ch_id)</code> | 读回最近一次设定的占空比(纯查询) |
| <code>hal_status_t hal_pwm_set_freq(uint8_t ch_id, uint32_t freq_hz)</code> | 调整整个实例的频率 |
| <code>hal_status_t hal_pwm_get_freq(uint8_t ch_id, uint32_t *freq_hz)</code> | 查询通道当前频率(实例级, 只读) |
| <code>hal_status_t hal_pwm_get_period(uint8_t ch_id, uint32_t *period)</code> | 读实例 period 寄存器原始值(调试/验收对照用) |
| <code>hal_status_t hal_pwm_get_threshold(uint8_t ch_id, uint32_t *thr0, uint32_t *thr1)</code> | 读通道阈值寄存器原始值 THR0/THR1(调试/验收对照用) |

## 故障与经验

占空比单位为千分比，500 表示 50%。同实例频率冲突应在配置硬件之前拒绝。设置值与实际输出需分开核对。

## 建议验证

检查 0、500、1000 和非法 1001。修改一路频率后测量同实例其他通道的周期与占空比。
