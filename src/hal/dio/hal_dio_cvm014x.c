/**
 * @version V1.0.1
 * @file hal_dio_cvm014x.c
 * @brief CVM014x 原始电平访问；通过 PSOR/PCOR/PTOR 提交单引脚原子写。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#include "hal_dio_internal.h"
#include "drivers/cpu/cva/CVM014x.h"
#include "reg/gpio_reg.h"
static GpioRegType *get_gpio_registers(const HalPort_LocationType *pin)
{
    static GpioRegType *const ports[] = { GPIOA, GPIOB, GPIOC, GPIOD, GPIOE };
    if ((pin == NULL) || (pin->port >= 5U) || (pin->pin >= 32U)) {
        return NULL;
    }
    return ports[pin->port];
}

void hal_dio_onchip_write(const HalPort_LocationType *pin, bool level)
{
    GpioRegType *gpio = get_gpio_registers(pin);
    if (gpio != NULL) {
        uint32_t mask = (uint32_t)1U << pin->pin;
        if (level) {
            GpioReg_SetPsorDatSet(gpio, mask);
        }
        else {
            GpioReg_SetPcorDatClr(gpio, mask);
        }
    }
}
int hal_dio_onchip_read(const HalPort_LocationType *pin)
{
    GpioRegType *gpio = get_gpio_registers(pin);
    if (gpio == NULL) {
        return -1;
    }
    return ((GpioReg_GetPdirDatIn(gpio) & ((uint32_t)1U << pin->pin)) != 0U) ? 1 : 0;
}

void hal_dio_onchip_toggle(const HalPort_LocationType *pin)
{
    GpioRegType *gpio = get_gpio_registers(pin);
    if (gpio != NULL) {
        GpioReg_SetPtorDatTog(gpio, (uint32_t)1U << pin->pin);
    }
}
