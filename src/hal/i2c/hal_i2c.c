/**
 * @file    hal_i2c.c
 * @brief   I2C 框架层 — 遍历 cfg_i2c 表批量初始化所有通道
 * @author  binbina
 * @version V1.0.2
 * @ingroup hal_i2c
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 更正重复启动和改速说明 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_i2c.h"
#include "periph/cfg_i2c.h"

/**
 * @brief 按 cfg_i2c_channels[] 表初始化所有 I2C 通道 依次调用每个通道的 hal_i2c_init(bus, default_baudrate)。 单个通道失败不中断, 继续初始化其余通道, 最后统一返回错误, 避免一路 I2C 挂掉就拖死整个启动流程。
 * @retval HAL_OK 全部通道初始化成功
 * @retval HAL_ERR_HARDWARE 至少一个通道初始化失败(典型: 时钟使能失败)
 * @pre hal_port_init() 已执行(I2C 引脚已配开漏 + ALT 复用)
 * @note 同速重复初始化幂等，正常运行时改速使用 hal_i2c_set_baudrate。
 */
hal_status_t hal_i2c_start(void)
{
    uint8_t      i;
    hal_status_t ret = HAL_OK;

    for (i = 0U; i < cfg_i2c_channel_count; i++) {
        const cfg_i2c_channel_t *ch = &cfg_i2c_channels[i];

        if (ch->bus == NULL) {
            continue;
        }

        if (hal_i2c_init(ch->bus, ch->default_baudrate) != HAL_OK) {
            ret = HAL_ERR_HARDWARE;   /* 记错但继续, 其余通道照常初始化 */
        }
    }

    return ret;
}
