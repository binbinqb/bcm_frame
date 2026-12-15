/**
 * @version V1.0.1
 * @file    hal_log.c
 * @brief   日志输出契约的**默认后端** —— 弱符号空实现
 * @ingroup hal_log
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_log.h"

/**
 * @brief 日志后端 —— 默认空实现
 * @param [in] lv 日志级别（本实现不使用）
 * @param [in] fmt 格式串（本实现不使用）
 * @param [in] ... 格式串参数（本实现不使用）
 * @note 覆盖方式：提供同名强符号，无需改本文件。
 */
__weak void hal_log_emit(hal_log_level_t lv, const char *fmt, ...)
{
    (void)lv;
    (void)fmt;
}

/**
 * @}
 */
