/**
 * @file    cfg_wdg.c
 * @brief   看门狗配置表实现（纯数据，零逻辑）
 *
 * @details 时间换算：LPO 128 kHz / 256 = 500 Hz ⇒ 1 tick = 2 ms；
 *          1000 ms 超时 = 500 ticks（未超 16 位上限）。
 *
 *          窗口模式在 bring-up 阶段关闭：窗口看门狗要求喂狗不早于
 *          `timeout - window`，若按 500 ms 周期喂而窗口又设得过宽，
 *          首次喂狗会落在窗口打开之前被判"过早喂狗"而复位。
 *          等喂狗周期实测稳定后再开窗口。
 *
 * @warning ① 使能内部看门狗的前提是**有人在喂**：
 *          主循环（裸机）或业务任务（RTOS）必须周期调用 `hal_wdg_task()`。
 *          生成的 main 模板已经包含该调用（`#if defined(CONFIG_WDG)`）。
 *          若把本表抄到没有喂狗调用的工程里，板子会每 1 s 复位一次。
 *
 *          @warning ② **本表在 2026-10-26 曾因「每 1 s 复位」被临时置为不使能，现已恢复。**
 *
 *          当时的误判：以为 `wdg_refresh_internal()` 的刷新序列没生效。
 *          实际根因在**生成的应用入口**，不在本驱动：
 *          生成的 `main.c` 只用 `#include "hal.h"`，而 `hal.h` 不带
 *          `autoconf.h` ⇒ `CONFIG_WDG` 在该编译单元里**未定义** ⇒
 *          `#if defined(CONFIG_WDG)` 把 `hal_wdg_task()` 整段预处理掉。
 *          于是「源码里明明有喂狗调用」，二进制里却根本没有该符号：
 *          编译 0 error、链接 0 warning、map 也看不出异常，
 *          只有上板才表现为每秒一次的复位。
 *          ⇒ 这次的教训不是「驱动坏了」，而是**宏不可见会静默删代码**。
 *
 *          修复（三处，缺一不可）：
 *            1. `hal.h` 注入 `#include "autoconf.h"` —— 配置随契约头可见；
 *            2. 生成器在 `main.c` 里显式写出该包含，并在 `CONFIG_WDG=y` 时
 *               自检模板里必须有 `hal_wdg_task`；
 *            3. `main.c` 条件包含 `hal_wdg.h`，消除 Pe223 隐式声明
 *               （MISRA C:2012 Rule 17.3 不允许隐式声明）。
 *
 *          修复后实测（COM2，见 `project/build/acceptance/hw/`）：
 *            - `wdg-enabled-12s.txt`：12 s 连续抓取只有 1 次启动、无复位；
 *            - `wdg-shell-diag.txt`：`wdg` 命令两次读数 喂狗 3 → 7、失败 0。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：仅登记内部看门狗（LPO 500 Hz、1000 ms 超时、500 ms 喂狗）；外部看门狗待引脚确认。同日定位「每 1 s 复位」真因是生成的 main 缺 autoconf.h 导致喂狗调用被预处理删除，非本驱动缺陷 |
 *
 * @ingroup cfg_periph
 */

#include <stddef.h>

#include "periph/cfg_wdg.h"
#include "hal_wdg.h"        /* hal_wdg_cfg_t 完整定义 */

const hal_wdg_cfg_t cfg_wdg_list[] = {
    {   /* [0] 内部 WDG —— 已使能；使能前提与历史误判见文件头 @warning ①② */
        .type       = HAL_WDG_TYPE_INTERNAL,
        .name       = "wdg_int",
        .feed_ms    = 500U,           /* 500 ms 喂一次 */
        .enabled    = true,
        .timeout_ms = 1000U,          /* 1000 ms 超时（500 ticks） */
        .window_en  = false,          /* bring-up 关闭窗口 */
        .gpio_pin   = NULL,
        .spi_bus    = NULL,
    },
};

const uint8_t cfg_wdg_count =
    (uint8_t)(sizeof(cfg_wdg_list) / sizeof(cfg_wdg_list[0]));
