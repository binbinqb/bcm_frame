# 电源模式

[返回 HAL](../readme.md)

先配置 PORT 唤醒脚并处理其他中断源，再请求低功耗。醒后先保存模式历史、端口唤醒位和引脚 pending，再清标志并恢复中断。

## 函数速查

[hal_power.h](../include/hal_power.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_power_init(void)</code> | 初始化 PMC（幂等；必须在使用其它 API 之前调用） |
| <code>hal_status_t hal_power_enter(hal_power_mode_t mode)</code> | 进入低功耗模式并在被唤醒后返回 |
| <code>hal_power_wake_src_t hal_power_wake_source(void)</code> | 读唤醒源（`PMC->WKSRC` 中被硬件置位的那个） |
| <code>void hal_power_wake_clear(void)</code> | 清全部唤醒源标志（`WKSRC` 的 bit0..bit9：PORTA~PORTE / RST / RTC / LPIT / LPTMR / CMP） |
| <code>void hal_power_mode_history_clear(void)</code> | 清模式历史位（`STOP_ST_FLG` / `STBY_ST_FLG`） |
| <code>uint32_t hal_power_wksrc_raw(void)</code> | 读 `PMC->WKSRC` 原始值（判据用，不做任何解释） |
| <code>bool hal_power_entered_stop(void)</code> | 本芯片是否曾经进入过 STOP 模式（`WKSRC.STOP_ST_FLG`） |
| <code>bool hal_power_entered_standby(void)</code> | 本芯片是否曾经进入过 STANDBY 模式（`WKSRC.STBY_ST_FLG`） |

## 故障与经验

CVM014x 的 STOP 对应内核浅睡，外设时钟可继续运行。STANDBY 当前未开放。任一已使能的挂起中断均可能导致立即返回，端口标志不能定位具体引脚。

## 建议验证

检查实际模式历史和唤醒引脚。睡眠期间暂停的毫秒节拍不能用于计算真实睡眠时长，另用独立时间源验证。
