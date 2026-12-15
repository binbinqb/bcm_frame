# 中断管理

[返回 HAL](../readme.md)

在打开外设中断之前配置优先级。数值 IRQ 入口和逻辑 ID 入口不要混用。暂停和恢复应配对，保存原屏蔽状态。

## 函数速查

[hal_irq.h](../include/hal_irq.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>void hal_irq_init(void)</code> | 初始化: 优先级分组(3 位抢占 + 0 子优先, 有效值 0~7) + SysTick 优先级 + 应用 cfg_irq 表 |
| <code>void hal_irq_critical_enter(void)</code> | 进入临界区: 抬 BASEPRI 至屏蔽阈值 + 嵌套计数 |
| <code>void hal_irq_critical_exit(void)</code> | 退出临界区: 嵌套计数归零才放开全部中断 |
| <code>void hal_irq_enable(uint16_t irqn)</code> | 使能指定中断(薄转发) |
| <code>void hal_irq_disable(uint16_t irqn)</code> | 禁能指定中断(薄转发) |
| <code>void hal_irq_clear_pending(uint16_t irqn)</code> | 清除指定中断挂起标志(薄转发) |
| <code>void hal_irq_enable_id(hal_irq_id_t id)</code> | 按逻辑 ID 使能中断 |
| <code>void hal_irq_disable_id(hal_irq_id_t id)</code> | 按逻辑 ID 禁用中断 |
| <code>void hal_irq_clear_pending_id(hal_irq_id_t id)</code> | 按逻辑 ID 清挂起状态 |
| <code>void hal_irq_suspend_all_except(hal_irq_id_t keep)</code> | 保存并关闭除 |
| <code>void hal_irq_restore_all(void)</code> | 恢复暂停前保存的中断使能状态 |

## 故障与经验

BASEPRI 阈值为 5，优先级 0 至 4 仍会执行。涉及这些写入者的短共享更新可用 OSIF。屏蔽期间禁止等待依赖被屏蔽中断的事件。

## 建议验证

在已有屏蔽的条件下嵌套进出，检查最终屏蔽值与进入前一致。外设源仍有效时只清 NVIC pending 可能再次触发。
