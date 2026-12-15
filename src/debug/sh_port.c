/**
 * @file    sh_port.c
 * @brief   Shell 平台装配 —— hal_uart → sh_io_t 适配 + 切面任务钩子
 *
 * @details 本文件是 `middleware/shell` 与平台之间的**唯一接缝**，承担三件事：
 *
 *          | 职责 | 说明 |
 *          |---|---|
 *          | I/O 适配 | 把 `hal_uart_read` / `hal_uart_write` / `hal_systick_ms` 包成 @ref sh_io_t |
 *          | 复位注入 | 把 `hal_reset_system` 交给 `*RST` 命令（middleware 不能直接依赖 HAL） |
 *          | 切面推进 | 覆盖 `hal_aspect_task_hook`，让主循环无 `#if` 地推进 shell |
 *
 *          @section SH_PORT_ASPECT 为什么把切面钩子放在这里
 *          改造前 `task/main.c` 直接调 `hal_sh_task()`，形成
 *          `platform.os → debug.shell` 反向依赖。改为弱符号挂点后：
 *          - `platform.os` 只调 @ref hal_aspect_task_hook（依赖 HAL 契约，合法）；
 *          - 本文件（切面）提供**强符号覆盖** ⇒ 推进 shell；
 *          - 切面切除 ⇒ 回落空实现，主循环侧**零 `#if`**。
 *          钩子与端口适配同属"shell 切面装配"，放在一个文件里，
 *          比再拆一个 40 行的 `sh_aspect.c` 更容易找到全貌。
 *
 * @note    遵守 MISRA C:2012 Required 规则。
 * @warning @ref hal_aspect_task_hook 在**任务上下文**被调用；
 *          @ref sh_task 本身非阻塞，满足该前提。
 *
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版。承接原 debug/shell/hal_sh_ext.c 的 UART 绑定职责，改为 sh_io_t 函数指针注入；新增复位能力注入；hal_aspect_task_hook 由删除的 hal_sh_core.c 迁入 |
 */

#include "sh_port.h"

#include "hal.h"            /* hal_aspect_task_hook —— 本文件以强符号覆盖 */
#include "hal_reset.h"      /* hal_reset_system —— *RST 的实际落点 */
#include "hal_systick.h"    /* hal_systick_ms —— sh_io_t 的时基 */

#include <stdint.h>

/* ── 绑定的 UART ────────────────────────────────────────────────── */

/** @brief 当前绑定的 UART（由 @ref sh_port_init 设置；NULL = 未绑定） */
static hal_uart_t *s_uart;

/* ── sh_io_t 三个实现 ───────────────────────────────────────────── */

/**
 * @brief 非阻塞读一个字节
 * @return 读到字节（0~255）；无数据或未绑定返回 -1
 */
static int sh_port_getc(void)
{
    uint8_t  c   = 0U;
    uint32_t got = 0U;

    if (s_uart == NULL) {
        return -1;
    }
    if ((hal_uart_read(s_uart, &c, 1U, &got) == HAL_OK) && (got > 0U)) {
        return (int)c;
    }
    return -1;
}

/**
 * @brief 阻塞写一段字节
 * @param[in] data 数据指针
 * @param[in] len  字节数
 * @note  shell 侧已把大批量输出摊成 ≤ @ref SH_TX_CHUNK 的小片，
 *        故这里的阻塞时长可控（115200 下 8 字节 ≈ 0.69 ms）。
 */
static void sh_port_write(const uint8_t *data, uint16_t len)
{
    if ((s_uart == NULL) || (data == NULL) || (len == 0U)) {
        return;
    }
    (void)hal_uart_write(s_uart, data, (uint32_t)len, NULL);
}

/**
 * @brief 毫秒时基
 * @return 系统毫秒计数
 */
static uint32_t sh_port_ms(void)
{
    return hal_systick_ms();
}

/** @brief shell 的 I/O 操作集（常驻对象，绑定后不得释放） */
static const sh_io_t s_sh_io = {
    .getc  = sh_port_getc,
    .write = sh_port_write,
    .ms    = sh_port_ms,
};

/* ── 对外接口 ───────────────────────────────────────────────────── */

void sh_port_bind_reset(void)
{
    sh_bind_reset(hal_reset_system);
}

hal_status_t sh_port_init(hal_uart_t *uart)
{
    if (uart == NULL) {
        return HAL_ERR_PARAM;
    }
    s_uart = uart;
    sh_port_bind_reset();
    return sh_bind_io(&s_sh_io);
}

/* ── 切面：周期推进钩子 ─────────────────────────────────────────── */

/**
 * @brief 切面周期推进钩子 —— **覆盖** `hal_lifecycle.c` 的 `__weak hal_aspect_task_hook`
 *
 * @details 改造前 `rtos/app_rtos.c` 与 `task/main.c` 直接调 `hal_sh_task()`，
 *          形成 `platform.os → debug.shell` 反向依赖。改为弱符号挂点后：
 *          - `platform.os` 只调 `hal_aspect_task_hook`（依赖 HAL 契约，合法）；
 *          - 本文件提供**强符号覆盖** ⇒ 推进 shell；
 *          - 切面切除 ⇒ 回落空实现（主循环侧**零 `#if`**）。
 *
 * @note    与 `debug/boot_report.c` 覆盖 `hal_boot_report_hook` 是同一套路。
 * @warning 调用点在任务上下文；@ref sh_task 本身非阻塞，满足要求。
 */
void hal_aspect_task_hook(void)
{
    sh_task();
}
