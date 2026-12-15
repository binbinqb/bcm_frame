# CVM0146 双路 CAN 矩阵与 RGB

打开 [Keil 工程](can_rgb_dbc.uvprojx)。沿用相邻 can_rgb 的启动入口与配置头、hal_evk 的 AC6 适配头，引用本地 CVA Keil SDK 2-3 的 middleware/dbc。业务文件为 [rgb.c](rgb.c)。

| 通道 | 矩阵 | 消息 | Byte0 bit 0、1、2 | 台架默认值 |
|---|---|---|---|---|
| CAN0 · CH1 · 250 kbit/s | [can0.dbc](can0.dbc) | LedStatus，0x18DA1E1A | Red、Green、Blue | 100 ms 周期加事件 |
| CAN1 · CH2 · 500 kbit/s | [can1.dbc](can1.dbc) | ButtonsCmd，0x18DA1EF1 | Btn1、Btn2、Btn3 | 500 ms 超时 |

经典 CAN 扩展帧，DLC 8。按钮按下为 1。PTD1、PTD3、PTA17 低电平点亮。灯态基于 GPIO 回读，不能检测灯珠损坏。上电初值全灭，超时全灭，下一帧恢复。发送初值由 fill 回调中的实际 GPIO 回读优先覆盖。输入有效时请求事件发送，超时切换也请求一次。持续无输入时仍有周期上报。

## 配置与生成

双击 [矩阵工具](../../tool/dbc_gen_tool/open_matrix.cmd) 编辑 [network.json](network.json)。具体字段见[工具说明](../../tool/dbc_gen_tool/readme.md)。Keil 的 board_cfg 组直接编译 generated/cfg_can.c。generated/dbc 组包含两套独立编解码文件与统一的 dbc_routes.c/h。资源统计见 [resources.json](generated/resources.json)。

rgb_start 在 HAL 启动后绑定 GPIO 并初始化 DbcComm，随后启动两路 CAN。rgb_poll 串行调用 hal_can_poll_all 和 dbc_routes_poll。无 RTOS 依赖。

## 验证

在当前目录运行。需要 Python、cantools、python-can、Kvaser CANlib、Keil 和 J-Link。仅在隔离台架上使用，Flash 参数覆盖 PFlash。周期报文需要 CAN0 侧有其他在线节点提供 ACK。

~~~powershell
python generate.py
python generate.py --check
.\run.ps1 -Target Debug -Flash -Test -Count 100
.\run.ps1 -Target Release -Flash -Test -Count 100
python bench_dbc.py 100
~~~

run.ps1 在构建前检查生成文件。bench_dbc.py 针对交付的 100/500 ms、全灭替代、允许事件的配置，调整策略后须同步测试预期。2026-12-15 两个目标均为 0 错误、1 条原厂 FlexCAN ret 可能未初始化告警，J-Link 回读成功。各通过 800 次事件响应，六个连续上报间隔在 99.99 至 100.04 ms 范围内。注入 DLC 7 和错误 ID 后，Debug 在 499.25 ms、Release 在 499.51 ms 观察到全灭，下一轮有效报文恢复。以上为台架观测，未验证整车高负载或真实 Bus-Off。
