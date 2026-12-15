# 数字输入输出

[返回 HAL](../readme.md)

PORT 完成注册和初始化后使用其句柄。读引脚采样，写普通数字输出，翻转使用硬件锁存操作。初始化后可在任务或 ISR 中调用。

## 函数速查

[hal_dio.h](../include/hal_dio.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_dio_read(HalDio_HandleType pin, bool *level)</code> | 读取数字输入或普通数字输出的引脚采样电平。 |
| <code>hal_status_t hal_dio_write(HalDio_HandleType pin, bool level)</code> | 写普通数字输出的物理电平。 |
| <code>hal_status_t hal_dio_toggle(HalDio_HandleType pin)</code> | 使用硬件翻转寄存器切换普通数字输出锁存值。 |

## 故障与经验

开漏写高表示释放驱动。写成功只说明已提交寄存器操作，负载是否动作需要独立反馈。模拟和复用模式不能任意当普通 GPIO 用。

## 建议验证

分别测试空指针、输入脚写入、输出翻转和外部拉低时的采样值。
