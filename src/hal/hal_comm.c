/**
 * @file hal_comm.c
 * @brief 集中记录错误和断言，退出临界区后再通知钩子。
 * @author  binbina
 * @version V1.1.3
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次把 P2 错误统计的读写放进 OsIf 临界区（PRIMASK），使优先级 0 的 CMU ISR 与任务不再撕裂 s_err_last / 丢计数（返修 R3） |
 * | V1.1.0 | 2026-10-26 | binbina | 新增 P0 断言落点 hal_assert_fail 及 hal_assert_count / hal_assert_get_last / 弱符号 hal_assert_hook；断言以 HAL_ERR_ASSERT 复用 hal_error_dispatch，使 P0 与 P2 共用同一可观测通道 |
 * | V1.1.1 | 2026-12-15 | binbina | 精简临界区设计说明，更新文档位置 |
 * | V1.1.2 | 2026-12-15 | binbina | 删除 hal_error_dispatch 中已使用参数前的冗余 (void)status 死语句 |
 * @ingroup hal_comm
 * | V1.1.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_comm.h"
#include "hal_osif.h"       /* hal_osif_critical_* —— P2 统计的跨上下文互斥 */

/** @brief 致命错误累计次数（P2 级，只增不清） */
static uint32_t  s_err_count;
/** @brief 最近一次致命错误的上下文 */
static hal_err_t s_err_last;

/** @brief 断言失败累计次数（P0 级，只增不清） */
static uint32_t          s_asrt_count;
/** @brief 最近一次断言失败的现场（file 为 NULL 表示从未断言过） */
static hal_assert_info_t s_asrt_last;

void hal_error_dispatch(hal_status_t status, hal_err_t err)
{
    hal_osif_crit_t crit;

    /* CMU ISR 也会写入，计数与快照一起保护，钩子在临界区外调用。 */
    crit = hal_osif_critical_enter();
    s_err_count++;
    s_err_last = err;
    hal_osif_critical_exit(crit);

    /* 通知可被应用层覆盖的钩子（默认弱实现=空） */
    hal_user_error_hook(status, err);
}

uint32_t hal_error_count(void)
{
    hal_osif_crit_t crit;
    uint32_t        count;

    crit = hal_osif_critical_enter();
    count = s_err_count;
    hal_osif_critical_exit(crit);
    return count;
}

hal_status_t hal_get_version(hal_version_t *out)
{
    if (out == NULL) {
        return HAL_ERR_PARAM;
    }
    out->major = (uint8_t)HAL_VERSION_MAJOR;
    out->minor = (uint8_t)HAL_VERSION_MINOR;
    out->patch = (uint8_t)HAL_VERSION_PATCH;
    out->str   = HAL_VERSION_STR;
    return HAL_OK;
}

hal_status_t hal_error_get_last(hal_err_t *out)
{
    hal_osif_crit_t crit;

    if (out == NULL) {
        return HAL_ERR_PARAM;
    }

    /* 读侧同样要互斥：ISR 正在写 s_err_last 时读到的是半新半旧的字段组合 */
    crit = hal_osif_critical_enter();
    *out = s_err_last;
    hal_osif_critical_exit(crit);
    return HAL_OK;
}

/**
 * @brief 应用层致命错误处理钩子（弱符号，默认空实现）
 * @param [in] status 错误码 @ref hal_status_t
 * @param [in] err 错误上下文（按值传递，无生命周期问题）
 * @note 覆盖方式：在应用层提供同名强符号即可，无需改本文件。
 */
__weak void hal_user_error_hook(hal_status_t status, hal_err_t err)
{
    (void)status;
    (void)err;
}

/**
 * @brief 断言失败落点 —— 由 @ref HAL_ASSERT 宏调用
 * @param [in] file 触发文件（仅保存指针，不复制内容）
 * @param [in] line 触发文件内行号
 * @note 不停机是有意为之：车规 ECU 不应因一条参数校验断言停在路上。
 * @warning 可在 ISR 上下文调用 ⇒ ③ 的覆盖实现必须 ISR 安全。
 */
void hal_assert_fail(const char *file, uint32_t line)
{
    hal_osif_crit_t crit;
    hal_err_t       err = { HAL_ERR_ASSERT, 0U, 0U };

    /* 与 P2 统计同理：断言可能被 ISR 与任务同时触发，8 字节现场写入非原子 */
    crit = hal_osif_critical_enter();
    s_asrt_count++;
    s_asrt_last.file = file;
    s_asrt_last.line = line;
    hal_osif_critical_exit(crit);

    /* 复用 P2 通道 ⇒ 应用层只实现一个 hook 即可覆盖 P0 与 P2 两类错误。 */
    err.extra = (uint16_t)(line & 0xFFFFU);
    hal_error_dispatch(HAL_ERR_ASSERT, err);

    /* 调试轨可覆盖成"打印 + 停机"；默认空实现（不停机） */
    hal_assert_hook(file, line);
}

uint32_t hal_assert_count(void)
{
    hal_osif_crit_t crit;
    uint32_t        count;

    crit = hal_osif_critical_enter();
    count = s_asrt_count;
    hal_osif_critical_exit(crit);
    return count;
}

hal_status_t hal_assert_get_last(hal_assert_info_t *out)
{
    hal_osif_crit_t crit;

    if (out == NULL) {
        return HAL_ERR_PARAM;
    }

    crit = hal_osif_critical_enter();
    *out = s_asrt_last;
    hal_osif_critical_exit(crit);
    return HAL_OK;
}

/**
 * @brief 断言通知钩子（弱符号，默认空实现）
 * @param [in] file 触发文件
 * @param [in] line 触发文件内行号
 * @note 覆盖方式：应用层提供同名强符号即可，无需改本文件。
 * @warning 可能被 ISR 调用 ⇒ 覆盖实现必须 ISR 安全。
 */
__weak void hal_assert_hook(const char *file, uint32_t line)
{
    (void)file;
    (void)line;
}
