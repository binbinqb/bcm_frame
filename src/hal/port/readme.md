# 引脚配置

[返回 HAL](../readme.md)

由链接段注册静态引脚。启动时先解析全部位置并检查重复，再配置硬件。按名称查找后缓存句柄，日常电平操作交给 DIO。

## 函数速查

[hal_port.h](../include/hal_port.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>bool hal_port_mode_is_input(HalPort_ModeType mode)</code> | 判断模式是否属于输入或模拟输入，不访问硬件。 |
| <code>bool hal_port_mode_is_output(HalPort_ModeType mode)</code> | 判断模式是否属于普通数字输出，不访问硬件。 |
| <code>bool hal_port_mode_is_af(HalPort_ModeType mode)</code> | 判断模式是否属于外设复用，不访问硬件。 |
| <code>hal_status_t hal_port_init(void)</code> | 预检并配置全部注册引脚。 |
| <code>bool hal_port_is_initialized(void)</code> | 查询全部引脚是否已成功配置；不触发初始化。 |
| <code>size_t hal_port_count(void)</code> | 返回只读注册项数量；可在初始化前查询。 |
| <code>HalPort_HandleType hal_port_at(size_t index)</code> | 按注册表下标查询描述符。 |
| <code>HalPort_HandleType hal_port_find(const char *name)</code> | 按诊断名称查找引脚，不改变硬件。 |
| <code>hal_status_t hal_port_wake_enable(HalPort_HandleType pin, HalPort_WakeEdgeType edge)</code> | 为已初始化的数字输入注册唤醒事件。 |
| <code>hal_status_t hal_port_wake_disable(HalPort_HandleType pin)</code> | 取消一个已初始化数字输入的唤醒配置及历史快照。 |
| <code>hal_status_t hal_port_wake_int_cfg(HalPort_HandleType pin, uint8_t *irq_cfg)</code> | 读取已初始化数字输入的硬件唤醒配置。 |
| <code>hal_status_t hal_port_wake_irq_flag(HalPort_HandleType pin, bool *is_set)</code> | 读取硬件唤醒标志，不清标志。 |
| <code>bool hal_port_wake_is_pending(HalPort_HandleType pin)</code> | 查询 ISR 锁存的单引脚唤醒命中位。 |
| <code>void hal_port_wake_clear(HalPort_HandleType pin)</code> | 清除一个引脚的 ISR 快照；不清其他引脚或改变引脚模式。 |

## 故障与经验

注册表最多 128 项。重复物理引脚即使名称不同也会冲突。注册数异常先查链接段是否保留，不能用临时构造的引脚对象代替句柄。

## 建议验证

覆盖空注册表、重复脚、容量边界和伪造句柄。唤醒后先记录引脚 pending，再清除。
