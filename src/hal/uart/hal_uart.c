/**
 * @file    hal_uart.c
 * @brief   UART 框架层 — 遍历 cfg_uart 表批量初始化所有通道
 * @author  binbina
 * @version 1.0.1
 * @ingroup hal_uart
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_uart.h"
#include "periph/cfg_uart.h"

/**
 * @brief 按 cfg_uart_channels[] 表初始化所有 UART 通道 依次调用每个通道的 hal_uart_init(uart, cfg)。 单个通道失败不中断, 继续初始化其余通道, 最后统一返回错误, 避免一路 UART 挂掉就拖死整个启动流程。
 * @retval HAL_OK 全部通道初始化成功
 * @retval HAL_ERR_HARDWARE 至少一个通道初始化失败(典型: 时钟使能失败)
 * @pre hal_port_init() 已执行(UART 引脚已配 ALT 复用)
 */
hal_status_t hal_uart_start(void)
{
    uint8_t      i;
    hal_status_t ret = HAL_OK;

    for (i = 0U; i < cfg_uart_channel_count; i++) {
        const cfg_uart_channel_t *ch = &cfg_uart_channels[i];

        if (ch->uart == NULL) {
            continue;
        }

        hal_status_t rc = hal_uart_init(ch->uart, &ch->cfg);

        if ((rc != HAL_OK) && (rc != HAL_ERR_ALREADY_INIT)) {
            ret = HAL_ERR_HARDWARE;   /* 记错但继续, 其余通道照常初始化 */
        }
    }

    return ret;
}
