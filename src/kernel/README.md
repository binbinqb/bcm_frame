# `src/kernel/` —— 通用组件（零项目依赖）

> **一句话定义**：**零项目依赖**、换一个项目也能直接拷走复用的组件。
>
> **判据**：「换一个项目还能用吗？」能 ⇒ 这里；不能 ⇒ 属于 `hal/` 或 `bsw/`。
> 更硬的判据：「它 include 了 `hal_*` / `cfg_*` 吗？」有 ⇒ 不在这里。

## 1 清单（实测，2026-10-27）

| 目录 / 文件 | 行数 | 用途 | 编译状态 |
|---|---:|---|---|
| `lwrb/` | 990 | 轻量环形缓冲（SPSC 无锁环：ISR 写 / 任务读） | ✅ 编入（`CONFIG_LWRB`） |
| `Common/crc32.c/.h` | 158 | CRC-32 查表 | ⏸ **未编入**（见下） |

> ⏸ **`crc32` 未编入是事实，不是遗漏**：`project/*/generated/sources.txt` 里 0 命中。
> 它保留给 Boot / 镜像完整性校验（见 [诊断与升级启动](../../doc/bcm_frame/10-设计/诊断与升级启动.md)），
> 到 F3 建立 Boot 镜像时才接线。
>
> **历史遗留说明**：本目录早先的说明文档还列过 `Common/crc8.c`、`Common/crc16.c`，
> 并声称 `crc32` 已编入 —— 这三条都与实际不符：前两个文件**物理上不存在**，
> `crc32` 从未进过源清单。以本表为准。
>
> **cJSON 已于 2026-10-08 移除**：零调用者，且是全工程唯一 `malloc/realloc` 来源
> （本工程 `Heap_Size = 0x100`，真调用必失败）。移除后固件保持**零动态内存**。

## 2 FreeRTOS 不在本目录

FreeRTOS 内核**已迁出** `src/kernel/`，现在位于 **`src/rtos/freertos/FreeRTOS-Kernel/`**（V11.3.1 上游完整树）。
`scripts/halmodel.py` 的 `OS_FREERTOS` 只取其中最小文件集：

```text
tasks.c  queue.c  list.c  timers.c
portable/IAR/ARM_CM4F/{port.c, portasm.s}
portable/MemMang/heap_4.c
```

其余 900+ 个文件（其它芯片的 port、`examples/`、`CMakeLists.txt`）**不参与编译**，
留在树上是为了"换芯片时不用重新下载上游"。

> ⚠ **当前 FreeRTOS 路径不可构建**：`projgen.py` 需要 `project/templates/FreeRTOSConfig.h`，
> 该模板尚不存在 ⇒ 选 `CONFIG_OS_FREERTOS=y` 会直接报错。两个现有工程都是裸机。
> 首次启用 RTOS 前要先补这个模板（V11.3.1 自带参考：
> `src/rtos/freertos/FreeRTOS-Kernel/examples/template_configuration/FreeRTOSConfig.h`）。

## 3 新增组件的准入条件

1. **零项目依赖** —— 不 include `hal_*` / `cfg_*` / `src` 下其他模块的头；
2. **可独立复用** —— 换项目可直接拷走；
3. **归入编译清单或显式标注"保留未编"** —— 不允许"在树上但没人知道它编不编"。

任一条不满足 ⇒ 不要放进 `kernel/`。

## 相关

- [源码组织与目录布局](../../doc/bcm_frame/10-设计/源码组织与目录布局.md) §4.9 —— 本目录的**目标形态**是并入 `src/util/`（`crc32` + `lwrb`）
- [模块索引](../../doc/bcm_frame/20-模块/README.md) —— 各外设模块的增量说明
