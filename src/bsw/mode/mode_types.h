/**
 * @file mode_types.h
 * @brief 双网模式公共类型
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#ifndef BCM_MODE_TYPES_H
#define BCM_MODE_TYPES_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
enum { MODE_NET_COUNT = 2, MODE_USERS = 8, MODE_WAKE_COUNT = 8 };
typedef enum {
    MODE_NO, /**< 禁止普通收发。 */
    MODE_SILENT, /**< 允许普通接收。 */
    MODE_FULL, /**< 允许普通收发。 */
    MODE_UNKNOWN, /**< 实际模式未知。 */
} Mode_Level;
typedef enum {
    MODE_OK, /**< 操作成功或命令已受理。 */
    MODE_BUSY, /**< 稍后再试。 */
    MODE_UNSUPPORTED, /**< 缺少能力。 */
    MODE_INVALID, /**< 参数或状态无效。 */
    MODE_TIMEOUT, /**< 操作超时。 */
    MODE_FAILED, /**< 执行失败。 */
} Mode_Result;
/**
 * @brief 在小于半个时基范围内判断截止时刻。
 * @param now_ms 当前单调毫秒时刻。
 * @param deadline_ms 待检查的毫秒期限。
 * @return 到期或超过期限时为真。
 */
static inline bool Mode_Due(uint32_t now_ms, uint32_t deadline_ms)
{
    return (now_ms - deadline_ms) < UINT32_C(0x80000000);
}
#endif
