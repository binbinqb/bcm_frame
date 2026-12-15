/**
 * @file hal_fwd.h
 * @brief 不透明类型前向声明，仅用于指针依赖。
 * @author  binbina
 * @version V1.0.2
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_FWD_H
#define HAL_FWD_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hal_can           hal_can_t;           /**< CAN 控制器实例 */
typedef struct hal_i2c           hal_i2c_t;           /**< I2C 通道实例   */
typedef struct hal_spi           hal_spi_t;           /**< SPI 通道实例   */
typedef struct hal_uart          hal_uart_t;          /**< UART 通道实例  */

typedef struct hal_can_mb_cfg    hal_can_mb_cfg_t;    /**< CAN 邮箱/滤波/波特率配置包 */
typedef struct hal_adc_ch        hal_adc_ch_t;        /**< ADC 物理通道描述符          */
typedef struct HalPort_PinTag    HalPort_PinType;    /**< Port 物理引脚描述符 */
typedef struct hal_wdg_cfg       hal_wdg_cfg_t;       /**< 看门狗配置条目              */
typedef struct hal_pwm_ch_cfg    hal_pwm_ch_cfg_t;    /**< PWM 通道配置条目            */
typedef struct hal_clock_cfg_item hal_clock_cfg_item_t; /**< 时钟配置条目              */
typedef struct hal_cmu_cfg_item  hal_cmu_cfg_item_t;  /**< CMU 监视配置条目            */

#ifdef __cplusplus
}
#endif

#endif /* HAL_FWD_H */
