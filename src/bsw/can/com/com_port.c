/**
 * @file    com_port.c
 * @brief   Com 时间源：裸机/HAL 毫秒实现
 *
 * @note 只做一件事：把 HAL 的单调毫秒转给 Com。FreeRTOS 工程若要改用内核
 *       tick，只改本文件（例如 `xTaskGetTickCount() * portTICK_PERIOD_MS`），
 *       Com 与主机用例都不用动 —— 这正是把时间源单列成 port 的原因。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：转调 hal_systick_ms（T11） |
 *
 * @ingroup bsw_com
 */

#include "com_port.h"
#include "hal_systick.h"

uint32_t Com_Port_NowMs(void)
{
    return hal_systick_ms();
}
