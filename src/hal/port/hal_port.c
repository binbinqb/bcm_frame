/**
 * @version V1.0.1
 * @file hal_port.c
 * @brief 唯一引脚注册表、预检、位置缓存和一次性配置。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#include "hal_port_internal.h"
#include <string.h>

#if defined(__CC_ARM) || (defined(__ARMCC_VERSION) && __ARMCC_VERSION >= 6000000)
    extern const unsigned int port_pins$$Base;
    extern const unsigned int port_pins$$Limit;
    #define HAL_PORT_REGISTRY_START  ((const HalPort_PinType *)&port_pins$$Base)
    #define HAL_PORT_REGISTRY_END    ((const HalPort_PinType *)&port_pins$$Limit)
#elif defined(__GNUC__)

    extern const HalPort_PinType __start_port_pins[] __attribute__((weak));
    extern const HalPort_PinType __stop_port_pins[] __attribute__((weak));
    #define HAL_PORT_REGISTRY_START  (__start_port_pins)
    #define HAL_PORT_REGISTRY_END    (__stop_port_pins)
#elif defined(__ICCARM__)
    #pragma section="port_pins"
    #define HAL_PORT_REGISTRY_START  ((const HalPort_PinType *)__section_begin("port_pins"))
    #define HAL_PORT_REGISTRY_END    ((const HalPort_PinType *)__section_end("port_pins"))
#else
    #error "unsupported compiler — need $$Base/$$Limit section symbols"
#endif

#define HAL_PORT_CAPACITY (128U)
static HalPort_LocationType s_ctx[HAL_PORT_CAPACITY];
static size_t s_count;
static bool s_initialized;
static hal_status_t lookup_pin(HalPort_HandleType pin, size_t *idx)
{
    uintptr_t address;
    uintptr_t base;
    uintptr_t offset;
    if (!s_initialized) {
        return HAL_ERR_NOT_INIT;
    }
    /* 依赖目标平坦地址空间；用 uintptr_t 校验外来句柄，避免无关对象指针相减。 */
    address = (uintptr_t)pin;
    base = (uintptr_t)HAL_PORT_REGISTRY_START;
    if (address < base) {
        return HAL_ERR_PARAM;
    }
    offset = address - base;
    if (((offset % sizeof(HalPort_PinType)) != 0U) ||
        ((offset / sizeof(HalPort_PinType)) >= s_count)) {
            return HAL_ERR_PARAM;
        }
    *idx = (size_t)(offset / sizeof(HalPort_PinType));
    return HAL_OK;
}

size_t hal_port_count(void)
{
    uintptr_t first = (uintptr_t)HAL_PORT_REGISTRY_START;
    uintptr_t last = (uintptr_t)HAL_PORT_REGISTRY_END;
    if (last < first) {
        return 0U;
    }
    return (size_t)((last - first) / sizeof(HalPort_PinType));
}

HalPort_HandleType hal_port_at(size_t index)
{
    return (index < hal_port_count()) ? &HAL_PORT_REGISTRY_START[index] : NULL;
}

HalPort_HandleType hal_port_find(const char *name)
{
    size_t i;
    if (name == NULL) {
        return NULL;
    }
    for (i = 0U; i < hal_port_count(); ++i) {
        if ((HAL_PORT_REGISTRY_START[i].name != NULL) && (strcmp(HAL_PORT_REGISTRY_START[i].name, name) == 0)) {
            return &HAL_PORT_REGISTRY_START[i];
        }
    }
    return NULL;
}

bool hal_port_is_initialized(void)
{
    return s_initialized;
}

hal_status_t hal_port_resolve(HalPort_HandleType pin, HalPort_LocationType *location)
{
    size_t i;
    hal_status_t rc;
    if (location == NULL) {
        return HAL_ERR_PARAM;
    }
    rc = lookup_pin(pin, &i);
    if (rc == HAL_OK) {
        *location = s_ctx[i];
    }
    return rc;
}

hal_status_t hal_port_init(void)
{
    size_t i;
    size_t j;
    size_t count = hal_port_count();
    hal_status_t rc;
    if (s_initialized) {
        return HAL_OK;
    }
    if (count > HAL_PORT_CAPACITY) {
        return HAL_ERR_OVERFLOW;
    }
    /* 全表校验及物理别名查重通过后才修改寄存器，避免非法配置只生效一半。 */
    for (i = 0U; i < count; ++i) {
        rc = hal_port_onchip_resolve(&HAL_PORT_REGISTRY_START[i], &s_ctx[i]);
        if (rc != HAL_OK) {
            return rc;
        }
        for (j = 0U; j < i; ++j) {
            if ((s_ctx[i].port == s_ctx[j].port) && (s_ctx[i].pin == s_ctx[j].pin)) {
                return HAL_ERR_PARAM;
            }
        }
    }
    rc = hal_port_onchip_init();
    if (rc != HAL_OK) {
        return rc;
    }
    for (i = 0U; i < count; ++i) {
        rc = hal_port_onchip_cfg(&HAL_PORT_REGISTRY_START[i], &s_ctx[i].port, &s_ctx[i].pin);
        if (rc != HAL_OK) {
            return rc;
        }
    }
    s_count = count;
    s_initialized = true;
    return HAL_OK;
}

static hal_status_t wake_check(HalPort_HandleType pin)
{
    HalPort_LocationType loc;
    hal_status_t rc = hal_port_resolve(pin, &loc);
    if (rc != HAL_OK) {
        return rc;
    }
    if ((pin->mode <= HAL_PORT_AIN) || (pin->mode >= HAL_PORT_PP0)) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    return HAL_OK;
}

hal_status_t hal_port_wake_enable(HalPort_HandleType pin, HalPort_WakeEdgeType edge)
{
    hal_status_t rc;
    if ((uint32_t)edge > (uint32_t)HAL_PORT_WAKE_HIGH) {
        return HAL_ERR_PARAM;
    }
    rc = wake_check(pin);
    return (rc == HAL_OK) ? hal_port_onchip_wake_enable(pin, edge) : rc;
}

hal_status_t hal_port_wake_disable(HalPort_HandleType pin)
{
    hal_status_t rc;

    rc = wake_check(pin);
    return (rc == HAL_OK) ? hal_port_onchip_wake_disable(pin) : rc;
}

hal_status_t hal_port_wake_int_cfg(HalPort_HandleType pin, uint8_t *value)
{
    hal_status_t rc;
    if (value == NULL) {
        return HAL_ERR_PARAM;
    }
    rc = wake_check(pin);
    return (rc == HAL_OK) ? hal_port_onchip_wake_int_cfg(pin, value) : rc;
}

hal_status_t hal_port_wake_irq_flag(HalPort_HandleType pin, bool *value)
{
    hal_status_t rc;
    if (value == NULL) {
        return HAL_ERR_PARAM;
    }
    rc = wake_check(pin);
    return (rc == HAL_OK) ? hal_port_onchip_wake_irq_flag(pin, value) : rc;
}

bool hal_port_wake_is_pending(HalPort_HandleType pin)
{
    return (wake_check(pin) == HAL_OK) && hal_port_onchip_wake_is_pending(pin);
}

void hal_port_wake_clear(HalPort_HandleType pin)
{
    if (wake_check(pin) == HAL_OK) {
        hal_port_onchip_wake_clear(pin);
    }
}
