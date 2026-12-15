# 系统时基

[返回 HAL](../readme.md)

裸机由 SysTick 中断累加毫秒。FreeRTOS 使用 1000 Hz 内核节拍。两种构建均要求 period_ms 等于 1。初始化时检查 DWT 是否开始计数。微秒等待依赖 DWT，调用前先成功初始化，阻塞等待期间计数器必须推进。

## 函数速查

[hal_systick.h](../include/hal_systick.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>int hal_systick_init(uint32_t core_clock_hz, uint32_t period_ms)</code> | 配置周期性 SysTick 中断 |
| <code>uint32_t hal_systick_ms(void)</code> | 读单调递增的本地时间 |
| <code>bool hal_systick_elapsed(uint32_t start_ms, uint32_t timeout_ms)</code> | 判断自 start_ms 起是否已超时(非阻塞) |
| <code>void hal_systick_delay_ms(uint32_t delay_ms)</code> | 毫秒级阻塞延时 |
| <code>void hal_systick_delay_us(uint32_t delay_us)</code> | 微秒级阻塞延时 |
| <code>uint32_t hal_systick_cycles(void)</code> | 读取 DWT 周期计数器当前值 |
| <code>uint32_t hal_systick_cycles_to_us(uint32_t cycles)</code> | 把 DWT 周期数换算成微秒 |
| <code>uint32_t hal_systick_core_hz(void)</code> | 取时基使用的主频 |
| <code>void hal_systick_irq_suspend(void)</code> | 静默 SysTick 中断（关 `SysTick->CTRL.TICKINT`），时基计数暂停 |
| <code>void hal_systick_irq_resume(void)</code> | 恢复暂停的 SysTick 中断 |
| <code>int hal_systick_impl_core_setup(uint32_t core_clock_hz)</code> | 内部：缓存内核时钟 + 一次性使能 DWT 周期计数器 |

## 故障与经验

旧公式把周期放在分母，传 2 会产生 0.5 ms 中断。现拒绝非 1 ms，微秒转换先用 64 位乘法、向上取整并分段。毫秒差值采用无符号减法，测量不能跨完整一圈。

暂停节拍时还要清除已挂起的 SysTick。曾出现 WFI 立即返回、唤醒源显示 NONE 的情况，单看 STOP 历史位会误判。恢复中断不会自动补回睡眠时间。

## 建议验证

120 MHz 下传给 SysTick_Config 的计数为 120000，LOAD 为 119999。测试 0、1、2 ms 和计数回绕。RTOS 调度前禁止 delay_ms，裸机时基自检使用 DWT。
