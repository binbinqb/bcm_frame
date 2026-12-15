# CVM0146 EVK 裸机 HAL 验证

打开 [hal_evk.uvprojx](hal_evk.uvprojx)。工程直接引用仓库 src/hal、src/cfg/platform、src/kernel/lwrb 和 CVM014x 驱动。入口为 [main.c](main.c)，测试配置是 [autoconf.h](autoconf.h)。PFlash 起址 0，向量表占 1 KiB，栈顶 0x2000F000。测试不擦写 DFlash 和外部 EEPROM。

## Keil 工程分组

Debug 和 Release 共用同一份文件清单，两个目标均从 PFlash 启动。分组是 µVision 的逻辑视图，仓库共享源码保持原路径。

| Group | 内容 |
|---|---|
| user | main.c、AC6 兼容头 |
| board_cfg | autoconf.h、各模块 cfg_*.c 和 cfg_*.h。SPI 配置由本工程提供 |
| trcv | trcv_tja1042.c/.h：EVK 双路 TJA1042 收发器端口 |
| src/cpu | 官方启动汇编、启动 C 文件、系统时钟、分散加载文件及 SDK 驱动 |
| src/hal/core | 生命周期、公共类型、日志、错误处理 |
| src/hal/模块名 | 各模块的通用实现、CVM014x 实例及对应的公开和内部头文件 |
| src/bsw/can/canif | CanIf 主实现及公开接口，回显表位于 board_cfg |
| src/bsw/mode | cantrcv 收发器控制及公共模式类型（NET0=CAN0，NET1=CAN1） |
| src/kernel/lwrb | 接收环形缓冲库 |

[工程生成脚本](create.py) 采用 SDK 2-3 的 uart_interrupt_rx_tx 例程 Debug_FLASH 目标。直接引用 startup_M014x.S、startup.c、system_M014x.c 和 CVM0146_flash.sct。官方启动流程负责 SRAM ECC 初始化及中断向量重定位。沿用外部晶振、MicroLIB、8 KiB 栈和端口注册段保留选项。FlexCAN 单独引用仓库版驱动，以保留 HAL 所需的 FlexCanDrv_ConfigureBounded 超时扩展。

## 复测

在本目录打开 PowerShell。使用本机 Keil MDK 5.43、Arm Compiler 6.24、CVA.M01.1.8.0、J-Link 8.98。运行主机测试需要 Python、python-can、pyserial 和 Kvaser CANlib。关闭其他占用 COM4 的串口工具。只在隔离的开发板台架上执行 CAN 测试。

~~~powershell
# 只编译
.\run.ps1 -Target Debug

# 全量构建、覆盖目标 PFlash、回读校验、复位、测试
.\run.ps1 -Target Release -Flash -Test -Count 1000

# 只测当前板上固件
python bench.py 100
~~~

脚本使用 -Flash 才下载。Keil 编译产生 HEX，脚本另从 AXF 导出 BIN 供 J-Link verifybin 校验。工程的设备下载流程使用外部 J-Link Commander。若安装路径不同，传入 -MDK 和 -JLink。修改源文件无需运行 create.py，该脚本重建 hal_evk.uvprojx 和 EVK 专用 cfg_canif.c。需要长期保留的分组或选项修改请同步写入 create.py。

## 接线与协议

依据《曦华科技 CVM0146 开发板快速入门》第 8、9 页和仓库引脚配置。

| 设备 | 连接 | 验证 |
|---|---|---|
| J-Link | SWD 2 MHz | CVM0146，校验后复位运行 |
| UART2 | PTD17 RX、PTE12 TX，COM4，115200 8N1 | 发送 ASCII 问号，无需换行。一条响应包括时基、外设和总线统计 |
| CAN0 | Kvaser CH1，API 0，250 kbit/s | PTE4/5，PTC1 低电平退出待机 |
| CAN1 | Kvaser CH2，API 1，500 kbit/s | PTC6/7，PTE13 低电平退出待机 |
| AT24C128 | I2C0，PTA2/3，100 kHz，地址 0x50 | 每次查询执行当前地址连续读 32 字节，内部读指针会推进 |
| LIS3DHTR | SPI1，PTB14 至 PTB17，PCS3，模式 3，1 MHz | 读 WHO_AM_I，期望 0x33，十进制 51 |
| ADC、DIO | PTC14、PTD2、PTA12 | 两路电位器原始值与 BTN1 引脚采样 |

CAN0/CAN1 收发器暂用 TJA1042。控制器上方由 cantrcv 管理收发器模式，EVK 端口 trcv_tja1042.c 用 PTC1/PTE13 的 STB 脚控制：低为 NORMAL，高为 STANDBY。TJA1042 无模式反馈和唤醒原因脚，反馈、唤醒查询如实返回不支持；启动时先由 cantrcv 把两路切到 NORMAL，再启动 CAN 控制器。

两路均测试经典 CAN。标准帧 0x621 回 0x622，扩展帧 0x123 回 0x124。DLC 为 8，载荷是 A5、控制器号、格式标记、55 AA C3、两字节大端序号。回复首字节改成 5A，其他字节保持不变。每路每种格式发送 Count 次，同步等待回复。c0 和 c1 依次为收到的测试帧、成功确认数、错误数。trcv 依次为收发器启动返回码和 NET0/NET1 已命令模式，0,0,0 表示两路已下发 NORMAL 命令，实际收发由台架确认。guard 的 -10,-1,-1 依次对应 SPI 重复初始化、非法 I2C 地址和零速率被拒绝。

## 2026-12-15 CanIf 台架记录

本工程启用 BCM_CANIF_EVK。CanIf 独占 HAL 发送确认入口，主循环按顺序调用 hal_can_poll_all 和 CanIf_MainFunction。回显表由 create.py 从项目 CAN 配置派生，未改常规诊断分配。诊断入口仅计数，不执行 UDS 服务。

| 目标 | PFlash 回读 | 每路正常回显 | 证据 |
|---|---|---|---|
| Debug O1 | 64424 字节 | 100 标准帧及 100 扩展帧 | [构建](log/canif_build_debug.txt) · [校验](log/canif_download_debug.txt) · [台架](log/canif_debug.json) |
| Release O2 | 68644 字节 | 1000 标准帧及 1000 扩展帧 | [构建](log/canif_build_release.txt) · [校验](log/canif_download_release.txt) · [台架](log/canif_release.json) |

两套构建均为 0 错误、1 条 SDK 警告。Release BIN SHA-256 为 cb4c62acfb156be23db56791e432eca9dd0ed28e65a0d30c3f574e5b7f08782e。台架按前后差值断言，正常回显阶段后另测以下路径。

- 向两路发错 IDE、未知 ID 与 DLC 7，不得回显。实测标准帧 0x123 和 0x620 增加 HAL 未匹配计数，扩展帧 0x621 未增加该计数。
- 用物理与功能请求 ID 检查 TP 入口。CAN1 无交付，CAN0 两种各交付一次。串口 tp 为这两个累计值。
- COM4 单字符 o、r、n 控制 CAN0 离线、只收、在线，s、g 停止和启动控制器。CAN0 离线或停止时 CAN1 仍回显，CAN0 重启后恢复。reject 依次为两路 HAL 未匹配、CanIf 长度拒绝和模式拒绝。lost 是两路接收队列溢出，run 是两路启动态。
- 未做真实 Bus-Off 故障注入。旧 IAR evk_app、evk_f2 工程的四份 map 缺失，accept_image --all 未通过。

## 2026-12-15 早期 HAL 直连测试记录

| 项目 | 结果 | 证据 |
|---|---|---|
| Debug，O1 | 0 错误，1 警告，校验 58532 字节 | [编译](log/debug.txt) · [下载](log/flash_debug.txt) |
| Release，O2 | 0 错误，1 警告，校验 61544 字节 | [编译](log/release.txt) · [下载](log/flash_release.txt) |
| Debug 双路 CAN | 每路 100 标准帧和 100 扩展帧往返 | [逐帧记录](log/debug_can.json) |
| Release 双路 CAN | 每路 1000 标准帧和 1000 扩展帧往返，确认各 2000，错误各 0 | [逐帧记录](log/release_can.json) |
| Release UART | 100 次查询成功，时钟 120 MHz，tick 和 CMU 成功，降级位 0，注册引脚 24 | [串口记录](log/uart.txt) |

Release BIN SHA-256 为 A967B0F861568F7642706E77D76130F2A8E326480D76E096344FA98714D6FEF3。

两个目标都使用 C11 和项目内 ac6.h 解决配置数组元素声明不完整及弱符号兼容问题。关闭了未使用参数告警。SDK flexcan_drv.c 的 FlexCanDrv_GetNodeStatus 在所有状态位均未命中时可能返回未初始化的 ret。该函数已被两个目标的链接器移除，可在 map 文件搜索 Removing flexcan_drv.o(.text.FlexCanDrv_GetNodeStatus)。未修改 SDK。

此次结果覆盖正常收发、部分参数拒绝和启动路径。ADC 未用标准源标定，DIO 未测试按键动作。DFlash 只检查初始化与容量。未测擦写、PWM、看门狗复位、低功耗、总线故障恢复、高负载并发和 FreeRTOS。外设可用性受该开发板接线和配置限制。
