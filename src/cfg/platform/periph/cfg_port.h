/**
 * @file    cfg_port.h
 * @brief   板级 GPIO 引脚实例声明
 *
 * @details 定义在 cfg_port.c（EXPORT_PORT 声明即注册），本文件只做 extern 声明。
 *          应用层用法：
 *          @code
 *            #include "periph/cfg_port.h"
 *            hal_dio_write(&port_LED_R, true);
 *          @endcode
 *
 * @section CFG_PORT_TRIM 与配置选择的关系
 *          外设复用脚随该外设的 CONFIG_* 一起裁剪：
 *          外设关掉 ⇒ 该脚不注册 ⇒ `hal_port_init()` 不会去配它的复用功能。
 *          板级常驻 IO（按键/指示灯）不属于任何外设，恒注册。
 *
 * @author  binbina
 * @version 1.0.0
 *
 * @ingroup cfg_periph
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：板级引脚注册表（真源由 CfgTools 输出，本文件为工程侧副本） |
 **/
#ifndef CFG_PORT_H
#define CFG_PORT_H

#include "hal_fwd.h"         /* HalPort_PinType — 前向声明 */
#include "autoconf.h"

/* ── 按键：按下 0 / 松开 1（低有效输入，内部上拉）────────────── */
extern const HalPort_PinType port_BTN1;       /**< PTA12 */
extern const HalPort_PinType port_BTN2;       /**< PTA13 */
extern const HalPort_PinType port_BTN3;       /**< PTA14 */

/* ── RGB 三色灯：0-ON / 1-OFF（推挽输出，初始灭）────────────── */
extern const HalPort_PinType port_LED_R;      /**< PTD1 */
extern const HalPort_PinType port_LED_G;      /**< PTD3 */
extern const HalPort_PinType port_LED_B;      /**< PTA17 */

#if defined(CONFIG_UART_2)
/* ── UART2（PTD17=RX, PTE12=TX, 复用 ALT3）── */
extern const HalPort_PinType port_UART2_TX;   /**< PTE12 */
extern const HalPort_PinType port_UART2_RX;   /**< PTD17 */
#endif

#if defined(CONFIG_ADC)
/* ── ADC 模拟输入（AIN：禁用数字功能，切模拟输入）── */
extern const HalPort_PinType port_ADC0_SE13;  /**< PTC15，IAN_VBAT 电池电压采样（分压 0.23） */
extern const HalPort_PinType port_ADC0_SE12;  /**< PTC14，AN_POT_1 电位计 1 */
extern const HalPort_PinType port_ADC1_SE2;   /**< PTD2，AN_POT_2 电位计 2 */
#endif

#if defined(CONFIG_I2C)
/* ── I2C0（PTA2=SDA, PTA3=SCL, 复用 ALT3, 开漏）── */
extern const HalPort_PinType port_I2C0_SDA;   /**< PTA2，EEPROM SDA */
extern const HalPort_PinType port_I2C0_SCL;   /**< PTA3，EEPROM_SCL */
extern const HalPort_PinType port_EEPROM_WP;  /**< PTE14，1=写保护 0=可写 */
#endif

#if defined(CONFIG_PWM)
/* ── PWM 输出（复用 ALT6，官方 pwm_lite_output 例程同配置）── */
extern const HalPort_PinType port_PWM0_OUT;   /**< PTD0，PWMLITE0 CH0 → PAD_PWM0 */
#endif

#if defined(CONFIG_CAN_0)
extern const HalPort_PinType port_CAN0_RX;    /**< PTE4，ALT5 */
extern const HalPort_PinType port_CAN0_TX;    /**< PTE5，ALT5 */
extern const HalPort_PinType port_CAN0_STB;   /**< PTC1，0=ACTIVE 1=STANDBY */
#endif

#if defined(CONFIG_CAN_1)
extern const HalPort_PinType port_CAN1_RX;    /**< PTC6，ALT3；复用后占用 ADC1_SE4/SE5 */
extern const HalPort_PinType port_CAN1_TX;    /**< PTC7，ALT3 */
extern const HalPort_PinType port_CAN1_STB;   /**< PTE13，0=ACTIVE 1=STANDBY */
#endif

#if defined(CONFIG_CAN_2)
extern const HalPort_PinType port_CAN2_RX;    /**< PTE25，ALT3 */
extern const HalPort_PinType port_CAN2_TX;    /**< PTE24，ALT3 */
extern const HalPort_PinType port_CAN2_STB;   /**< PTE23，0=ACTIVE 1=STANDBY */
#endif

/* CAN3（PTA10/PTA11/PTE0）不注册：PTA10=SWJ_TDO_SWO / PTA11=JTAG_TRST 是调试口，
 * 切 ALT3 会占用调试功能且 pin_mux 表标注 '*' 约束；且 HAL 侧无 CAN3 实例实现。 */

/* 扩展芯片 IO（PCA95xx / RS2260）不在本文件 —— 引脚池只管片内 PTxx。 */

#endif /* CFG_PORT_H */
