/**
 * @file    hal_can_cmd.h
 * @brief   CAN Shell 调试命令公共接口
 * @author  binbina
 * @version 1.0.1
 * @ingroup hal_can
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_CAN_CMD_H
#define HAL_CAN_CMD_H

#include "hal_comm.h"
#include "hal_can.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 注册 CAN 调试 sniffer 回调到所有通道(仅调用一次)
 * @retval HAL_OK 成功
 * @note 应在 @ref hal_can_start_all 之后、主循环之前调用一次。
 */
hal_status_t hal_can_cmd_attach(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_CAN_CMD_H */
