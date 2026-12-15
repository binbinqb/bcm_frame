# CVM014x 硬件抽象层

公开接口在 `include/`，厂商 SDK 绑定放在平台实现。配置表负责描述通道。调用者持有实例指针，驱动维护运行状态。

## 启动与失败处理

1. `Hal_EarlyInit()` 在其他外设初始化前锁存复位原因，清硬件黏滞位。
2. `Hal_Init()` 设置时钟、中断、引脚和已启用外设。必需模块失败沿用停机策略。I2C、SPI、UART、PWM 失败记入 `degraded`，其他通道继续初始化。
3. 完成上层装配，再调用 `Hal_Start()`。先配置 CMU 与时基，再启动已启用的看门狗并通知报告钩子。时基配置或裸机自检失败返回 `HAL_ERR_HARDWARE`。调用方必须检查返回值，此时看门狗可能已经启动。
4. 用 `Hal_BootInfo()` 查询各路结果。CMU 和看门狗单项失败仍走诊断路径。按构建开关解释字段，未编译模块的零值不代表硬件通过。RTOS 调度前的 tick_ok 为 2，表示未进行裸机自检。

## 函数速查

[hal.h](include/hal.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t Hal_EarlyInit(void)</code> | HAL 层"最早一步"—— 锁存复位原因 |
| <code>hal_status_t Hal_Init(void)</code> | 基础外设初始化编排（含时钟，是 HAL 初始化的第一步） |
| <code>hal_status_t Hal_Start(void)</code> | 启动监控与时基（装配之后调用） |
| <code>const hal_boot_info_t *Hal_BootInfo(void)</code> | 取 HAL 启动自检结果（只读） |
| <code>void hal_boot_report_hook(hal_boot_stage_t stage)</code> | 启动报告挂点（弱符号，默认空实现） |
| <code>void hal_aspect_task_hook(void)</code> | 切面周期推进挂点（弱符号，默认空实现） |

## 模块导航

| 模块 | 使用要点 |
|---|---|
| [ADC 模数转换](adc/readme.md) | 初始化后用实例号和物理通道读 12 位原始值。 |
| [Flash 缓存](cache/readme.md) | 初始化后按区域配置可缓存性。 |
| [CAN 控制器](can/readme.md) | 单实例的 send、poll、stop 和 deinit 由一个任务串行执行。 |
| [外设时钟](clock/readme.md) | 启动代码管理系统时钟树。 |
| [时钟监测](cmu/readme.md) | 配置监测通道后启动，读取高限、低限与总故障。 |
| [数据 Flash](dflash/readme.md) | 先查容量、基地址和 EEE 模式。 |
| [数字输入输出](dio/readme.md) | PORT 完成注册和初始化后使用其句柄。 |
| [程序 Flash](flash/readme.md) | 按基址和大小先检查目标范围。 |
| [I2C 主机](i2c/readme.md) | 每条总线由单任务串行操作。 |
| [中断管理](irq/readme.md) | 在打开外设中断之前配置优先级。 |
| [短临界区](osif/readme.md) | enter 返回原 PRIMASK，exit 按后进先出顺序原样传回。 |
| [引脚配置](port/readme.md) | 由链接段注册静态引脚。 |
| [电源模式](power/readme.md) | 先配置 PORT 唤醒脚并处理其他中断源，再请求低功耗。 |
| [脉宽调制](pwm/readme.md) | 初始化先核对实例、通道和引脚。 |
| [复位管理](rst/readme.md) | 启动最早阶段锁存原因，再清硬件黏滞位。 |
| [SPI 主机](spi/readme.md) | 单任务串行传输，禁止在 ISR 中调用。 |
| [系统时基](tick/readme.md) | 裸机由 SysTick 中断累加毫秒。 |
| [串口](uart/readme.md) | 中断接收，任务发送。 |
| [看门狗](wdg/readme.md) | 完成装配和时基初始化后启动。 |
| [公共类型与诊断](include/readme.md) | hal_types.h 定义共享配置，hal_fwd.h 用于只依赖指针的声明，hal_comm.h 提供状态码、断言和错误记录，hal_log.h 提供日志接口。 |

## 维护和验证

修改公共逻辑后核对同族实例。SPI 重复初始化现在返回 HAL_ERR_ALREADY_INIT。I2C 健康实例改速走 set_baudrate。UART 每轮只投递开始时已排队的数据。调用方须按实例串行化，命令行与业务任务也不能并发操作同一总线。

在本目录运行 `python test_hal.py`，需 Python 3 和 GCC。测试从源文件提取函数，用硬件桩模拟边界情况，并验证撤掉保护时用例会失败。

模块中的验证条目是测试建议。主机模拟无法证明引脚、电气时序、中断优先级和目标镜像正确。交付前还需核对 Debug 与 Release 构建、镜像符号及台架记录。

## 注释约定

源码文件头只保留职责摘要与修改记录；接口契约放在 `include/*.h`，模块级使用约束与排查经验维护在各模块 readme.md，代码中不保留评审、实测或旧实现过程叙述。
