/**
 * @file    hal_can_priv.h
 * @brief   CAN HAL 内部接缝 —— 框架层与平台实现之间的私有合同
 * @author  binbina
 * @version 1.0.1
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | 1.0.0 | 2026-10-27 | binbina | 首版：随 T01/T03 引入，承接 `hal_can_dispatch_tx_confirm()` |
 * @ingroup hal_can
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_CAN_PRIV_H
#define HAL_CAN_PRIV_H

#include "hal_can.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 分发一次发送确认到已注册回调（框架层实现）
 * @param [in] controller 控制器实例号
 * @param [in] can_id 报文 ID
 * @param [in] req_token 请求令牌（未跟踪发送为 @ref HAL_CAN_TOKEN_NONE）
 * @param [in] result 终态结果（见 @ref hal_can_tx_confirm_t）
 * @note 任务上下文调用：只被 `poll()` 与 `stop/deinit` 的路径调用， 因此回调里可以安全地做上层状态机推进，不会与 ISR 竞争。
 * @note 未注册回调时直接返回（确认丢弃，诊断计数由调用方自行维护）。 本层不排队、不重放：确认的时效性就是"当圈有效"。
 * @warning 平台实现不得保存 @p req_token 之外的上层状态，也不得反过来查询 回调是谁 —— 那是框架层的事，实例只管报告事实。
 */
void hal_can_dispatch_tx_confirm(uint8_t controller, uint32_t can_id,
                                 uint32_t req_token, hal_status_t result);

#ifdef __cplusplus
}
#endif

#endif /* HAL_CAN_PRIV_H */
