/**
 * @file    com_port.h
 * @brief   Com 的时间源接缝（唯一与平台/OS 相关的一处）
 *
 * @details Com 本体不 include 任何 OS 或 HAL 头：它只调 @ref Com_Port_NowMs。
 *          裸机实现直接转 `hal_systick_ms()`；FreeRTOS 实现可换成
 *          `xTaskGetTickCount()*portTICK_PERIOD_MS` 或继续用 HAL 毫秒 ——
 *          **切换只改 `com_port.c`，Com 的调度语义不变**。
 *
 * @note  必须单调递增、32 位可回绕；单位毫秒。
 * @warning 不要在实现里做"取整到 tick"的处理：Com 用无符号差值比较，
 *          自己会处理回绕；截断只会引入额外抖动。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：Com 时间源接缝（T11） |
 *
 * @ingroup bsw_com
 */
#ifndef COM_PORT_H
#define COM_PORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 当前毫秒时刻（单调、32 位回绕安全） */
uint32_t Com_Port_NowMs(void);

#ifdef __cplusplus
}
#endif

#endif /* COM_PORT_H */
