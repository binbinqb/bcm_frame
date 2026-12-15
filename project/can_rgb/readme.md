# CVM0146 裸机 CAN 灯控

打开 [can_rgb.uvprojx](can_rgb.uvprojx)，使用仓库根目录说明的 SDK、Keil AC6 和相邻 hal_evk/ac6.h。保留 HAL 启动需要的时钟、中断、引脚和 CMU 配置，工程内 cfg_can.c 独立配置两路 CAN。CAN0_STB、CAN1_STB 由板级引脚配置初始化为低。无需 CanIf、PduR、RTOS、诊断栈或配置生成器。

| 方向 | Kvaser | 速率 | 扩展 ID | 字节 0 的 bit 0、1、2 |
|---|---|---|---|---|
| 输入 CAN1 | CH2 | 500 kbit/s | 0x18DA1EF1 | BTN1、BTN2、BTN3，按下为 1 |
| 输出 CAN0 | CH1 | 250 kbit/s | 0x18DA1E1A | R、G、B，点亮为 1 |

两路为经典 CAN 数据帧，DLC 8。输入高五位及其余字节忽略，输出保留位和其余字节清零。01 红，02 绿，04 蓝，07 全亮，00 全灭。灯由 PTD1、PTD3、PTA17 低电平驱动。输出表示 GPIO 输入寄存器读值换算的状态，无法检测 LED 是否损坏。

## 行为

main.c 执行平台启动。rgb_start 在 HAL 启动后绑定引脚、注册收发回调并启用双路。rgb_poll 在主循环轮询 HAL。收到有效帧后更新引脚、读回并申请发送。上电全灭，断流保持最后状态，不做周期发送。发送积压时合并为最新状态，merged 统计合并次数。IO 失败不报虚假状态，发送失败等待下一次有效输入，调试器可查看 io_errors 和 tx_errors。

## 台架

仅连接隔离开发板。当前 ID 是测试约定，接入诊断前先核对整车通信矩阵。运行脚本会覆盖 PFlash。主机需要 python-can、Kvaser CANlib 和 J-Link。

~~~powershell
.\run.ps1 -Target Debug -Flash -Test -Count 100
.\run.ps1 -Target Release -Flash -Test -Count 100
~~~

每轮检查八种组合，交替设置输入保留位。额外注入错 ID、DLC 7 和错误通道，检查无响应。测试结束发送全灭。切回原验证程序需重新烧录 hal_evk。
