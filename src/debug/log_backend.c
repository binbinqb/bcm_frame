/**
 * @file    log_backend.c
 * @brief   日志后端（debug 切面）—— 覆盖 @ref hal_log_emit 弱符号，转发给 shell
 *
 * @details 本文件是 `docs/80` §5.3「**shell 只是 backend**」的落点：
 *
 *          ```
 *          LOG_INFO(...)  →  hal_log_emit()（弱符号）  →  本文件  →  sh_print()
 *          ```
 *
 *          @section LOG_BE_WHY 为什么要有这一层
 *          改造前 `nvm_boot.c` / `prog_prep.c` / `prog_confirm.c` / `isotp_port.c`
 *          直接 `#include "sh.h"` 并调 `sh_print()`，形成 **4 条反向依赖**
 *          （业务 → debug 切面），使「`debug.shell = none` 可整体切除」不成立。
 *          改为经弱符号契约（@ref hal_log.h）后，**依赖方向恒为「调用方 → 契约」**，
 *          本切面被切除时自动回落空实现 ⇒ 调用方**不需要任何 `#if`**。
 *
 *          @section LOG_BE_BIND 端口绑定
 *          shell 必须先绑定 UART 才能输出（`sh_port_init`）。该调用过去写在
 *          `task/main.c`（§5.4 的 7 条违规之一），现由**切面装配点**
 *          `debug/boot_report.c` 统一绑定（最早的切面入口，早于任何输出）。
 *
 * @note    归属 module `debug.log` —— 属切面本体，`debug.shell = none` 时可不编入。
 * @note    遵守 MISRA C:2012 Required 规则。
 * @warning 不得在 ISR 中调用（本文件最终写 UART，可能阻塞）。
 *
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 建立修改记录。shell 迁至 middleware/shell，转发目标由 hal_sh_vprint 改为 sh_vprint，头文件改包含 sh.h |
 *
 * @defgroup debug_log 日志后端（切面）
 * @ingroup  debug
 * @{
 */

#include "hal_log.h"

#include "sh.h"             /* sh_vprint */

#include <stdarg.h>

/**
 * @brief 日志后端 —— **覆盖** @ref hal_log_emit 弱符号
 *
 * @param[in] lv   日志级别（**当前全量输出**；过滤策略见 @ref hal_log_level_t 的 @note）
 * @param[in] fmt  printf 风格格式串
 * @param[in] ...  与 `fmt` 对应的参数
 *
 * @note  shell 端口由**切面装配点**绑定（`debug/boot_report.c`，§5.4①）——
 *        本文件不再重复绑定（避免两处 owner）。
 */
void hal_log_emit(hal_log_level_t lv, const char *fmt, ...)
{
    va_list ap;

    (void)lv;   /* 当前不按级别过滤 */

    va_start(ap, fmt);
    (void)sh_vprint(fmt, ap);
    va_end(ap);
}

/** @} */
