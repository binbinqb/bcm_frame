# Bcm_Frame

面向 CVM0146 的轻量车身控制器框架。当前主线在裸机上运行双路 CAN，使用独立 DBC、Python 生成代码和厂家 DbcComm 完成按钮输入、RGB 控制与灯态反馈。

## 从哪个工程开始

| 工程 | 用途 |
|---|---|
| [can_rgb_dbc](project/can_rgb_dbc/readme.md) | 当前集成入口，支持周期和事件发送、接收超时、信号初值与替代值 |
| [can_rgb](project/can_rgb/readme.md) | 手写 CAN 收发与 RGB 基线，便于对照生成代码 |
| [hal_evk](project/hal_evk/readme.md) | 开发板外设与 HAL 验证 |

## 快速开始

1. 准备 Keil MDK、Arm Compiler 6 和 CVA.M01 设备包。将已获授权的 CVA M01xx SDK 2-3 Keil 版解压到 `src/cpu/CVM014x/CVA_MCU_SDK_M01xx++++KEIL/CVA_MCU_SDK_M01xx_2-3/`。检查 `platform/devices/CVM014x` 与 `middleware/dbc`，保留仓库内适配过的 [FlexCAN 驱动](src/cpu/CVM014x/drivers/flexcan/flexcan_drv.c)。
2. 在仓库根目录运行以下命令，检查提交的生成物与矩阵一致。

```powershell
python -m pip install -r project/can_rgb_dbc/requirements.txt
python project/can_rgb_dbc/generate.py --check
```

3. 打开 [Keil 工程](project/can_rgb_dbc/can_rgb_dbc.uvprojx)，选择 Debug 或 Release 构建。保留相邻两个工程目录，主工程引用其中的启动入口与适配头。
4. 硬件回归另需 J-Link、Kvaser CANlib 和 python-can。仅在隔离台架按[工程说明](project/can_rgb_dbc/readme.md)烧录，Flash 会覆盖 PFlash。

## 验证一条业务链路

| 总线 | Kvaser | 经典 CAN 扩展帧，DLC 8 | 默认行为 |
|---|---|---|---|
| CAN1 | CH2，500 kbit/s | [ButtonsCmd](project/can_rgb_dbc/can1.dbc) 0x18DA1EF1 | Byte0 位 0 至 2 控制红、绿、蓝灯 |
| CAN0 | CH1，250 kbit/s | [LedStatus](project/can_rgb_dbc/can0.dbc) 0x18DA1E1A | 相同位序返回 GPIO 灯态，每 100 ms 上报并支持事件触发 |

在 CAN1 发送 `05 00 00 00 00 00 00 00`，预期红、蓝灯亮，CAN0 返回 Byte0 为 `05`。停止发送约 500 ms 后全灭，下一帧有效输入恢复。CAN0 需要在线节点提供 ACK。GPIO 回读只能反映引脚电平。

## 修改矩阵与回归

双击 [open_matrix.cmd](tool/dbc_gen_tool/open_matrix.cmd) 编辑 [network.json](project/can_rgb_dbc/network.json)，查看邮箱分配与负载估算。报文布局在各自 DBC 内修改。详见[工具说明](tool/dbc_gen_tool/readme.md)和[资源报告](project/can_rgb_dbc/generated/resources.json)。

```powershell
python project/can_rgb_dbc/generate.py
python project/can_rgb_dbc/generate.py --check
python -B tool/dbc_gen_tool/test_generate.py
python -B tool/dbc_gen_tool/test_matrix.py
python -B tool/dbc_gen_tool/test_runtime.py
```

界面测试需要 Tk 和桌面环境，运行时测试需要 MinGW GCC 和本地 SDK。老工程 create.py 依赖另备的 tools/cfg_tool 和矩阵，当前 DBC 工程使用上述 generate.py。

## 后续方向

下一步先让业务能区分信号初值、有效值和超时替代值，再验证双路独立恢复、调度和看门狗。后续按需求接入 ISO-TP、UDS、NVM、实际负载、低功耗和升级功能。当前示例 ID 在接入诊断前需重新核对。

开发流程见 [agent.md](agent.md)。完整厂商 SDK、芯片手册、根目录 doc/ 和台架日志仅保存在本地。
