/**
 * @file    cfg_port.c
 * @brief   板级 GPIO 注册 — EXPORT_PORT 声明即注册
 *
 * @details 纯数据：EXPORT_PORT 把描述符放进 `port_pins` 段，
 *          `hal_port_init()` 遍历该段完成配置。
 *          应用层句柄 = `&port_LED_R`（extern 声明在 cfg_port.h）。
 *
 * @section CFG_PORT_SRC 来源与确认状态
 *          引脚分配取自项目既有的 pinmux 表（`pin_mux.xlsx` / CfgTools 生成区），
 *          与 `hal_uart.h` 注释中 UART2 = PTD17/P TE12 的记载互为独立印证。
 *
 *          ⚠ 两处**未经原理图确认**的条目已按"不猜引脚"原则处理：
 *            - 外部看门狗喂狗脚：原表自述 `TODO: 引脚待原理图确认, 暂用 PTE15 占位`
 *              ⇒ **本表不注册该脚**。因此 `cfg_wdg.c` 只登记内部看门狗，
 *                外部看门狗在引脚确认前不可用（详见 WB-06 交付报告）。
 *            - CAN3：占用 JTAG 调试口，且 HAL 无实例实现 ⇒ 不注册。
 *
 * @note 配置与硬件参数沿用既有表；不以编译通过宣称 MISRA 合规。
 *
 * @author  binbina
 * @version 1.0.1
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次外设复用引脚随各自 CONFIG_* 开关裁剪；并清除对不存在的 CONFIG_WDG_EXT 的引用 |
 *
 * @ingroup cfg_periph
 */

#include "periph/cfg_port.h"
#include "hal_port.h"

#include "autoconf.h"

/* ══════════════════════════════════════════════════════════════
 * 板级常驻 IO（不属于任何外设，恒注册）
 * ══════════════════════════════════════════════════════════════ */

/* ── 按键：按下 0 / 松开 1（低有效输入，内部上拉）── */
EXPORT_PORT(BTN1     , HAL_PORT_IPU, PTA12, 0);
EXPORT_PORT(BTN2     , HAL_PORT_IPU, PTA13, 0);
EXPORT_PORT(BTN3     , HAL_PORT_IPU, PTA14, 0);

/* ── RGB 三色灯：0-ON / 1-OFF（推挽输出，初始灭）── */
EXPORT_PORT(LED_R    , HAL_PORT_PP1, PTD1, 0);
EXPORT_PORT(LED_G    , HAL_PORT_PP1, PTD3, 0);
EXPORT_PORT(LED_B    , HAL_PORT_PP1, PTA17, 0);

/* ══════════════════════════════════════════════════════════════
 * 外设复用脚（随该外设的 CONFIG_* 一起裁剪）
 * ══════════════════════════════════════════════════════════════ */

#if defined(CONFIG_UART_2)
/* ── UART2（PTD17=RX, PTE12=TX, 复用 ALT3）── */
EXPORT_PORT(UART2_TX , HAL_PORT_AFPP, PTE12, 3);
EXPORT_PORT(UART2_RX , HAL_PORT_AFIN, PTD17, 3);
#endif

#if defined(CONFIG_ADC)
/* ── ADC 模拟输入（AIN：禁用数字功能，切模拟输入）── */
EXPORT_PORT(ADC0_SE13, HAL_PORT_AIN, PTC15, 0);  /* IAN_VBAT 电池电压采样（分压 0.23） */
EXPORT_PORT(ADC0_SE12, HAL_PORT_AIN, PTC14, 0);  /* AN_POT_1 电位计 1 */
EXPORT_PORT(ADC1_SE2 , HAL_PORT_AIN, PTD2, 0);   /* AN_POT_2 电位计 2 */
#endif

#if defined(CONFIG_I2C)
/* ── I2C0（PTA2=SDA, PTA3=SCL, 复用 ALT3, 开漏）── */
EXPORT_PORT(I2C0_SDA , HAL_PORT_AFOD, PTA2, 3);  /* EEPROM SDA */
EXPORT_PORT(I2C0_SCL , HAL_PORT_AFOD, PTA3, 3);  /* EEPROM_SCL */
/* EEPROM 写保护（AT24C128：1=保护, 0=可写）。
 * ★ 必须用 **PP0**（推挽、初始 0）而不是 PP1：PP1 是"初始 1"，
 *   上电即写保护 —— 而本框架里**没有任何地方**会去放开它，
 *   现象是"i2c write 返回 0（总线 ACK）但数据读回仍是旧值"，极难查。
 *   EXPORT_PORT 的第 4 个参数是**复用功能号(alt)**，不是初始电平，
 *   写成 `..., PTE14, 0)` 也不会让引脚变低 —— 电平只由 mode 决定。
 * 需要临时保护时用 `dio EEPROM_WP 1`。 */
EXPORT_PORT(EEPROM_WP, HAL_PORT_PP0, PTE14, 0);
#endif

#if defined(CONFIG_PWM)
/* ── PWM 输出（复用 ALT6，官方 pwm_lite_output 例程同配置）── */
EXPORT_PORT(PWM0_OUT , HAL_PORT_AFPP, PTD0, 6);  /* PWMLITE0 CH0 → PAD_PWM0 */
#endif

#if defined(CONFIG_CAN_0)
EXPORT_PORT(CAN0_RX  , HAL_PORT_AFIN, PTE4, 5);
EXPORT_PORT(CAN0_TX  , HAL_PORT_AFPP, PTE5, 5);
EXPORT_PORT(CAN0_STB , HAL_PORT_PP0, PTC1, 0);
#endif

#if defined(CONFIG_CAN_1)
EXPORT_PORT(CAN1_RX  , HAL_PORT_AFIN, PTC6, 3);  /* 复用后占用 ADC1_SE4/SE5 */
EXPORT_PORT(CAN1_TX  , HAL_PORT_AFPP, PTC7, 3);
EXPORT_PORT(CAN1_STB , HAL_PORT_PP0, PTE13, 0);
#endif

#if defined(CONFIG_CAN_2)
EXPORT_PORT(CAN2_RX  , HAL_PORT_AFIN, PTE25, 3);
EXPORT_PORT(CAN2_TX  , HAL_PORT_AFPP, PTE24, 3);
EXPORT_PORT(CAN2_STB , HAL_PORT_PP0, PTE23, 0);
#endif
