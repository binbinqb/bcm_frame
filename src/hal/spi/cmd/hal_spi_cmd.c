/**
 * @file hal_spi_cmd.c
 * @brief SPI Shell 使用字节缓冲，命令见上级目录 readme.md。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 限制字节命令为八位帧，校验通道、读写长度和字节范围 |
 * | V1.0.2 | 2026-12-15 | binbina | 删除本地 parse_hex/parse_dec，改用 shell 公共解析 sh_parse_hex/sh_parse_u32 |
 */

#include "hal_spi.h"
#include "periph/cfg_spi.h"
#include "sh.h"
#include <string.h>
#include <stdint.h>

/* 取通道指针, 越界返回 NULL 并提示 */
static hal_spi_t *bus_from_arg(int argc, char *argv[], uint8_t *idx)
{
    uint32_t n;

    if ((argc < 3) || (cfg_spi_channel_count == 0U)) {
        hal_sh_print("spi: need a configured channel\r\n");
        return NULL;
    }

    if (!sh_parse_u32(argv[2], &n)) {
        hal_sh_print("spi: '%s' is not a channel\r\n", argv[2]);
        return NULL;
    }
    if (n >= (uint32_t)cfg_spi_channel_count) {
        hal_sh_print("spi: bad channel %u\r\n", (unsigned int)n);
        return NULL;
    }
    if (idx != NULL) {
        *idx = (uint8_t)n;
    }
    return cfg_spi_channels[n].bus;
}

/* 从 argv[start..] 解析十六进制字节流（整串严格十六进制），返回帧数 */
static uint32_t parse_bytes(int argc, char *argv[], int start,
                            uint8_t *buf, uint32_t size)
{
    int      idx;
    uint32_t len = 0U;

    if ((argc <= start) || ((uint32_t)(argc - start) > size)) {
        return 0U;
    }
    for (idx = start; idx < argc; idx++) {
        uint32_t value;

        if (!sh_parse_hex(argv[idx], &value) || (value > UINT8_MAX)) {
            return 0U;
        }
        buf[len] = (uint8_t)value;
        len++;
    }
    return len;
}

static void spi_cmd_list(void)
{
    uint8_t i;

    for (i = 0U; i < cfg_spi_channel_count; i++) {
        const cfg_spi_channel_t *ch = &cfg_spi_channels[i];
        hal_spi_diag_t diag;

        if (ch->bus == NULL) {
            continue;
        }
        hal_spi_get_diag(ch->bus, &diag);
        hal_sh_print("[%u] %-4s %-3s baud=%u fb=%u tx=%u rx=%u to=%u err=%u\r\n",
                     (unsigned int)i, ch->name,
                     (ch->bus->initialized != 0U) ? "ON" : "OFF",
                     (unsigned int)ch->cfg.baudrate,
                     (unsigned int)ch->cfg.frame_bits,
                     (unsigned int)diag.tx_count,
                     (unsigned int)diag.rx_count,
                     (unsigned int)diag.timeout_count,
                     (unsigned int)diag.error_count);
    }
}

static void spi_cmd_write(int argc, char *argv[])
{
    uint8_t      n = 0U;
    hal_spi_t   *u = bus_from_arg(argc, argv, &n);
    uint8_t      buf[32];
    uint32_t     len;
    hal_status_t st;

    if (u == NULL) {
        return;
    }
    if ((u->initialized == 0U) || (u->frame_bits != HAL_SPI_FRAME_8BIT)) {
        hal_sh_print("spi: requires active 8-bit channel\r\n");
        return;
    }
    len = parse_bytes(argc, argv, 3, buf, (uint32_t)sizeof(buf));
    if (len == 0U) {
        hal_sh_print("spi w <n> <d0..dN>\r\n");
        return;
    }

    st = hal_spi_write(u, buf, len);
    hal_sh_print("spi w %s %uB -> %d\r\n",
                 cfg_spi_channels[n].name,
                 (unsigned int)len, (int)st);
}

static void spi_cmd_read(int argc, char *argv[])
{
    uint8_t      n = 0U;
    hal_spi_t   *u = bus_from_arg(argc, argv, &n);
    uint8_t      buf[32];
    uint32_t     len;
    uint32_t     i;
    hal_status_t st;

    if (u == NULL) {
        return;
    }
    if ((u->initialized == 0U) || (u->frame_bits != HAL_SPI_FRAME_8BIT)) {
        hal_sh_print("spi: requires active 8-bit channel\r\n");
        return;
    }
    if (argc < 4) {
        hal_sh_print("spi r <n> <len>\r\n");
        return;
    }
    if (!sh_parse_u32(argv[3], &len) || (len == 0U) || (len > (uint32_t)sizeof(buf))) {
        hal_sh_print("spi: length 1..32\r\n");
        return;
    }

    (void)memset(buf, 0, sizeof(buf));
    st = hal_spi_read(u, buf, len);

    hal_sh_print("spi r %s %uB -> %d [",
                 cfg_spi_channels[n].name,
                 (unsigned int)len, (int)st);
    for (i = 0U; i < len; i++) {
        hal_sh_print("%02X ", (unsigned int)buf[i]);
    }
    hal_sh_print("]\r\n");
}

static void spi_cmd_xfer(int argc, char *argv[])
{
    uint8_t      n = 0U;
    hal_spi_t   *u = bus_from_arg(argc, argv, &n);
    uint8_t      tx[32];
    uint8_t      rx[32];
    uint32_t     len;
    uint32_t     i;
    hal_status_t st;

    if (u == NULL) {
        return;
    }
    if ((u->initialized == 0U) || (u->frame_bits != HAL_SPI_FRAME_8BIT)) {
        hal_sh_print("spi: requires active 8-bit channel\r\n");
        return;
    }
    len = parse_bytes(argc, argv, 3, tx, (uint32_t)sizeof(tx));
    if (len == 0U) {
        hal_sh_print("spi x <n> <d0..dN>\r\n");
        return;
    }

    (void)memset(rx, 0, sizeof(rx));
    st = hal_spi_transfer(u, tx, rx, len);

    hal_sh_print("spi x %s %uB -> %d rx=[",
                 cfg_spi_channels[n].name,
                 (unsigned int)len, (int)st);
    for (i = 0U; i < len; i++) {
        hal_sh_print("%02X ", (unsigned int)rx[i]);
    }
    hal_sh_print("]\r\n");
}

static void spi_cmd_info(int argc, char *argv[])
{
    uint8_t        n = 0U;
    hal_spi_t     *u = bus_from_arg(argc, argv, &n);
    hal_spi_diag_t diag;

    if (u == NULL) {
        return;
    }
    hal_spi_get_diag(u, &diag);
    hal_sh_print("%s baud=%u fb=%u tx=%u rx=%u to=%u err=%u last_err=%d\r\n",
                 cfg_spi_channels[n].name,
                 (unsigned int)hal_spi_get_baudrate(u),
                 (unsigned int)u->frame_bits,
                 (unsigned int)diag.tx_count,
                 (unsigned int)diag.rx_count,
                 (unsigned int)diag.timeout_count,
                 (unsigned int)diag.error_count,
                 (int)diag.last_error);
}

static int cmd_spi(int argc, char *argv[])
{
    if (argc < 2) {
        hal_sh_print("spi list|w|r|x|info|deinit\r\n");
        return 0;
    }

    if (strcmp(argv[1], "list") == 0) {
        spi_cmd_list();
    } else if (strcmp(argv[1], "w") == 0) {
        spi_cmd_write(argc, argv);
    } else if (strcmp(argv[1], "r") == 0) {
        spi_cmd_read(argc, argv);
    } else if (strcmp(argv[1], "x") == 0) {
        spi_cmd_xfer(argc, argv);
    } else if (strcmp(argv[1], "info") == 0) {
        spi_cmd_info(argc, argv);
    } else if (strcmp(argv[1], "deinit") == 0) {
        uint8_t    n = 0U;
        hal_spi_t *u = bus_from_arg(argc, argv, &n);

        if (u != NULL) {
            (void)hal_spi_deinit(u);
            hal_sh_print("spi %s deinit ok\r\n", cfg_spi_channels[n].name);
        }
    } else {
        hal_sh_print("spi: unknown '%s'\r\n", argv[1]);
    }

    return 0;
}

HAL_SH_EXPORT_CMD(spi, cmd_spi, "spi -- list|w|r|x|info|deinit");
