/**
 * @file    hal_uart_cmd.c
 * @brief   UART Shell 调试命令(CVM014x)
 * 命令列表:
 * uart list                列出 cfg_uart 全部通道: 状态/波特率/收发诊断
 * uart send <n> <text...>  向通道 n 发送文本(空格合并, 自动补 \r\n)
 * uart info <n>            显示通道 n 诊断(错误/溢出计数)
 * uart deinit <n>          反初始化通道 n
 * 示例:
 * uart list                查看全部通道
 * uart send 2 hello        向 UART2 发送 "hello\r\n"
 * uart info 0              查看 UART0 诊断
 * 注意: 通道号 n = cfg_uart_channels[] 下标(0~3);
 * 参数解析走 sh_parse_u32(严格整串十进制), 非法通道号明确报错。
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，删除本地宽松 parse_dec，改用 sh_parse_u32 严格解析通道号 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_uart.h"
#include "periph/cfg_uart.h"
#include "sh.h"
#include <string.h>
#include <stdint.h>

/* 取通道指针, 越界返回 NULL 并提示 */
static hal_uart_t *ch_from_arg(int argc, char *argv[], uint8_t *idx)
{
    uint32_t n;

    if (argc < 3) {
        hal_sh_print("uart: need channel id (0~%u)\r\n",
                     (cfg_uart_channel_count > 0U)
                         ? (unsigned int)(cfg_uart_channel_count - 1U) : 0U);
        return NULL;
    }

    if (!sh_parse_u32(argv[2], &n)) {
        hal_sh_print("uart: '%s' is not a channel\r\n", argv[2]);
        return NULL;
    }
    if (n >= (uint32_t)cfg_uart_channel_count) {
        hal_sh_print("uart: bad channel %u\r\n", (unsigned int)n);
        return NULL;
    }
    if (idx != NULL) {
        *idx = (uint8_t)n;
    }
    return cfg_uart_channels[n].uart;
}

static void uart_cmd_list(void)
{
    uint8_t i;

    for (i = 0U; i < cfg_uart_channel_count; i++) {
        const cfg_uart_channel_t *ch = &cfg_uart_channels[i];
        hal_uart_diag_t diag;

        hal_uart_get_diag(ch->uart, &diag);
        hal_sh_print("[%u] %-5s %-3s baud=%u err=%u ovf=%u\r\n",
                     (unsigned int)i, ch->name,
                     (ch->uart->initialized != 0U) ? "ON" : "OFF",
                     (unsigned int)ch->cfg.baud,
                     (unsigned int)diag.rx_err_count,
                     (unsigned int)diag.rx_ovf_count);
    }
}

static void uart_cmd_send(int argc, char *argv[])
{
    uint8_t      n = 0U;
    hal_uart_t  *u = ch_from_arg(argc, argv, &n);
    int          idx;
    uint32_t     written;
    hal_status_t st = HAL_OK;

    if (u == NULL) {
        return;
    }
    if (u->initialized == 0U) {
        hal_sh_print("uart: %s not init\r\n", cfg_uart_channels[n].name);
        return;
    }

    for (idx = 3; idx < argc; idx++) {
        st = hal_uart_write(u, (const uint8_t *)argv[idx],
                            (uint32_t)strlen(argv[idx]), &written);
        if (st != HAL_OK) {
            break;
        }
        if (idx < (argc - 1)) {
            st = hal_uart_write(u, (const uint8_t *)" ", 1U, &written);
            if (st != HAL_OK) {
                break;
            }
        }
    }
    if (st == HAL_OK) {
        st = hal_uart_write(u, (const uint8_t *)"\r\n", 2U, &written);
    }

    hal_sh_print("uart send %s -> %d\r\n",
                 cfg_uart_channels[n].name, (int)st);
}

static void uart_cmd_info(int argc, char *argv[])
{
    uint8_t      n = 0U;
    hal_uart_t  *u = ch_from_arg(argc, argv, &n);
    hal_uart_diag_t diag;

    if (u == NULL) {
        return;
    }
    hal_uart_get_diag(u, &diag);
    hal_sh_print("%s init=%u err=%u ovf=%u last_err=%d\r\n",
                 cfg_uart_channels[n].name,
                 (unsigned int)u->initialized,
                 (unsigned int)diag.rx_err_count,
                 (unsigned int)diag.rx_ovf_count,
                 (int)diag.last_error);
}

static int cmd_uart(int argc, char *argv[])
{
    if (argc < 2) {
        hal_sh_print("uart list|send|info|deinit\r\n");
        return 0;
    }

    if (strcmp(argv[1], "list") == 0) {
        uart_cmd_list();
    } else if (strcmp(argv[1], "send") == 0) {
        uart_cmd_send(argc, argv);
    } else if (strcmp(argv[1], "info") == 0) {
        uart_cmd_info(argc, argv);
    } else if (strcmp(argv[1], "deinit") == 0) {
        uint8_t      n = 0U;
        hal_uart_t  *u = ch_from_arg(argc, argv, &n);

        if (u != NULL) {
            (void)hal_uart_deinit(u);
            hal_sh_print("uart %s deinit ok\r\n", cfg_uart_channels[n].name);
        }
    } else {
        hal_sh_print("uart: unknown '%s'\r\n", argv[1]);
    }

    return 0;
}

HAL_SH_EXPORT_CMD(uart, cmd_uart, "uart -- list|send|info|deinit");
