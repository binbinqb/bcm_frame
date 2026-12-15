/**
 * @file hal_log.h
 * @brief 日志级别与输出接口，输出实现由链接配置决定。
 * @ingroup  hal
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_LOG_H
#define HAL_LOG_H

#include "hal_comm.h"   /* 公共契约（含 stdint / stdbool / stddef 入口） */

/** @brief 日志级别 */
typedef enum {
    HAL_LOG_LV_DEBUG = 0,   /**< 调试细节：正常流程不关注 */
    HAL_LOG_LV_INFO  = 1,   /**< 常规状态：启动/切换/确认 */
    HAL_LOG_LV_WARN  = 2,   /**< 可恢复异常：重试、降级、判据未达成 */
    HAL_LOG_LV_ERROR = 3    /**< 错误：失败且需人工介入 */
} hal_log_level_t;

/**
 * @brief 日志输出后端入口（弱符号，默认空实现）
 * @param [in] lv 日志级别 @ref hal_log_level_t（后端可选据此过滤）
 * @param [in] fmt printf 风格格式串（不得为 NULL）
 * @param [in] ... 格式串参数（个数/类型须与 `fmt` 一致）
 * @note 覆盖方式：提供同名强符号即可（见 `src/debug/log_backend.c`）， 本文件与所有调用方均无需改动。
 * @warning 调用点为应用上下文（非 ISR）；覆盖实现不得在 ISR 中被调用。
 */
void hal_log_emit(hal_log_level_t lv, const char *fmt, ...);

/** @brief 调试级日志（见 @ref hal_log_level_t） */
#define LOG_DEBUG(...)   hal_log_emit(HAL_LOG_LV_DEBUG, __VA_ARGS__)
/** @brief 常规信息级日志（见 @ref hal_log_level_t） */
#define LOG_INFO(...)    hal_log_emit(HAL_LOG_LV_INFO,  __VA_ARGS__)
/** @brief 警告级日志（见 @ref hal_log_level_t） */
#define LOG_WARN(...)    hal_log_emit(HAL_LOG_LV_WARN,  __VA_ARGS__)
/** @brief 错误级日志（见 @ref hal_log_level_t） */
#define LOG_ERROR(...)   hal_log_emit(HAL_LOG_LV_ERROR, __VA_ARGS__)

/**
 * @}
 */

#endif /* HAL_LOG_H */
