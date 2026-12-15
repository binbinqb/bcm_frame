# ADC 模数转换

[返回 HAL](../readme.md)

初始化后用实例号和物理通道读 12 位原始值。外部复用器先选通并等待稳定，再采样。换算函数的参考电压输入单位均为 V。

## 函数速查

[hal_adc.h](../include/hal_adc.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_adc_init(void)</code> | 初始化所有 ADC 实例(配置软件触发, 关闭全部转换通道) |
| <code>hal_status_t hal_adc_read_raw(uint8_t instance, uint8_t phys_ch, uint16_t *raw)</code> | 底层硬件读: instance + 物理通道 → raw(启动一次转换并轮询完成) |
| <code>float hal_adc_raw_to_volt(uint16_t raw, float vref)</code> | raw → 引脚电压 (纯计算, 平台无关) |
| <code>uint32_t hal_adc_raw_to_mv(uint16_t raw, float vref)</code> | raw → 引脚电压 (纯计算, 平台无关, 整数毫伏) |

## 故障与经验

SDK 配置后需切回软件触发，否则写 SC0 不启动转换，轮询 COCO 将超时。曾在命令中手算毫伏时漏乘 1000。显示 mV 用 hal_adc_raw_to_mv，板上分压另算。0x1F 表示关闭通道，转换超时不得把输出当作零伏。

## 建议验证

给固定电压，比较原始值、V 和 mV。切换外部通道后检查首个样本。
