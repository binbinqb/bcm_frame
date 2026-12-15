/**
 * @file board_f2.h
 * @brief EVK 双网测试配置入口。
 * @details 仅在选择双网测试路由时装配。
 * @par
 * 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|双网测试配置|

 */
#ifndef BOARD_F2_H
#define BOARD_F2_H
#include "hal_comm.h"
/** @brief 初始化双网组件。 @return HAL_OK 或配置错误。 */
hal_status_t BoardF2_Init(void);
/** @brief 在板级调度上下文推进模式。 @return 无。 */
void BoardF2_Run(void);
#endif
