/**
 * @version V1.0.1
 * @file hal_dio.c
 * @brief 校验句柄与方向后访问 MCU 数字电平，不修改引脚配置。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#include "hal_dio.h"
#include "hal_dio_internal.h"
hal_status_t hal_dio_write(HalDio_HandleType pin, bool level)
{
    HalPort_LocationType loc;
    hal_status_t rc = hal_port_resolve(pin, &loc);
    if (rc != HAL_OK) {
        return rc;
    }
    if (!hal_port_mode_is_output(pin->mode)) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    hal_dio_onchip_write(&loc, level);
    return HAL_OK;
}

hal_status_t hal_dio_read(HalDio_HandleType pin, bool *level)
{
    HalPort_LocationType loc;
    int value;
    hal_status_t rc;
    if (level == NULL) {
        return HAL_ERR_PARAM;
    }
    rc = hal_port_resolve(pin, &loc);
    if (rc != HAL_OK) {
        return rc;
    }
    if ((pin->mode <= HAL_PORT_AIN) || (pin->mode >= HAL_PORT_AFIN)) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    value = hal_dio_onchip_read(&loc);
    if (value < 0) {
        return HAL_ERR_HARDWARE;
    }
    *level = (value != 0);
    return HAL_OK;
}

hal_status_t hal_dio_toggle(HalDio_HandleType pin)
{
    HalPort_LocationType loc;
    hal_status_t rc = hal_port_resolve(pin, &loc);
    if (rc != HAL_OK) {
        return rc;
    }
    if (!hal_port_mode_is_output(pin->mode)) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    hal_dio_onchip_toggle(&loc);
    return HAL_OK;
}
