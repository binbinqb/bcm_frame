/**
 * @version V1.0.1
 * @file hal_port_internal.h
 * @brief Port/Dio 内部位置解析和平台边界；配置与应用禁止直接包含。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_PORT_INTERNAL_H
#define HAL_PORT_INTERNAL_H
#include "hal_port.h"
typedef struct {
    uint8_t port; /**< 端口索引，范围 0～4。 */
    uint8_t pin;  /**< 引脚索引，范围 0～31。 */
} HalPort_LocationType;
hal_status_t hal_port_resolve(HalPort_HandleType pin, HalPort_LocationType *location);
hal_status_t hal_port_onchip_init(void);
/* resolve 只校验且不改寄存器；cfg 只供 Port 初始化或显式唤醒恢复使用。 */
hal_status_t hal_port_onchip_resolve(const HalPort_PinType *pin, HalPort_LocationType *location);
hal_status_t hal_port_onchip_cfg(const HalPort_PinType *pin, uint8_t *port, uint8_t *index);
hal_status_t hal_port_onchip_wake_enable(HalPort_HandleType pin, HalPort_WakeEdgeType edge);
hal_status_t hal_port_onchip_wake_disable(HalPort_HandleType pin);
hal_status_t hal_port_onchip_wake_int_cfg(HalPort_HandleType pin, uint8_t *value);
hal_status_t hal_port_onchip_wake_irq_flag(HalPort_HandleType pin, bool *value);
bool hal_port_onchip_wake_is_pending(HalPort_HandleType pin);
void hal_port_onchip_wake_clear(HalPort_HandleType pin);
#endif
