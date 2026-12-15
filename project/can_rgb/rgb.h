/**
 * @file rgb.h
 * @brief 裸机 RGB 业务入口
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 裸机 RGB 业务入口 |
 */
#ifndef CAN_RGB_H
#define CAN_RGB_H

#include "hal_comm.h"

/** @brief HAL 启动成功后调用一次。成功返回 HAL_OK，失败时禁止进入轮询。 */
hal_status_t rgb_start(void);

/** @brief 主循环连续调用，串行处理两路 CAN 与灯状态上报。 */
void rgb_poll(void);

#endif
