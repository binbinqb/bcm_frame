/**
 * @version V1.0.1
 * @file hal_dio_internal.h
 * @brief Dio 内部平台接口；只接收 Port 已校验的位置。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_DIO_INTERNAL_H
#define HAL_DIO_INTERNAL_H
#include "../port/hal_port_internal.h"
void hal_dio_onchip_write(const HalPort_LocationType *pin, bool level);
int hal_dio_onchip_read(const HalPort_LocationType *pin);
void hal_dio_onchip_toggle(const HalPort_LocationType *pin);
#endif
