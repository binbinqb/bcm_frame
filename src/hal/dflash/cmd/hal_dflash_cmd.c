/**
 * @file    hal_dflash_cmd.c
 * @brief   DFlash 调试 shell 命令(`dflash`)
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，删除本地 parse_u32，改用 sh_parse_u32_auto 统一严格解析 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stddef.h>
#include <string.h>

#include "hal_dflash.h"
#include "sh.h"

/**
 * read 命令单次最大读出长度(字节), 防止刷屏
 */
#define DFLASH_CMD_READ_MAX     (256U)

/**
 * write 命令单次最大写字节数(2 个 phrase)
 */
#define DFLASH_CMD_WRITE_MAX    (16U)

/* 内部辅助 */

/**
 * @brief 按每行 16 字节格式打印 hex dump
 * @param addr 数据起始地址(仅用于行首标注)
 * @param buf 数据缓冲
 * @param len 长度(字节)
 */
static void dump_hex(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    uint32_t i;

    for (i = 0U; i < len; i++) {
        if ((i % 16U) == 0U) {
            hal_sh_print("\r\n%08X:", (unsigned int)(addr + i));
        }
        hal_sh_print(" %02X", buf[i]);
    }
    hal_sh_print("\r\n");
}

/** @brief 模块信息子命令 */
static void cmd_info(void)
{
    hal_sh_print("dflash: %s\r\n  base=0x%08X size=%uKB sector=1KB phrase=8B\r\n",
                 (hal_dflash_base() != 0U) ? "READY" : "NOT-INIT",
                 (unsigned int)hal_dflash_base(),
                 (unsigned int)(hal_dflash_size() / 1024U));

    if (hal_dflash_base() != 0U) {
        hal_sh_print("  EEE partition : %s\r\n",
                     hal_dflash_is_eee() ? "ON (本模块可用 128KB)"
                                         : "OFF (可用 256KB)");
    } else {
        hal_sh_print("  EEE partition : (未初始化, 无法判定)\r\n");
    }
}

/* 主命令分发 */

/**
 * @brief dflash 主命令入口
 * @param [in] argc 参数个数(含命令名)
 * @param [in] argv 参数表
 * @return 0
 */
static int dflash_cmd(int argc, char *argv[])
{
    uint32_t addr;
    uint32_t len;
    uint8_t  buf[DFLASH_CMD_READ_MAX];
    bool     blank;

    if ((argc < 2) || (strcmp(argv[1], "info") == 0)) {
        cmd_info();
        return 0;
    }

    if ((strcmp(argv[1], "blank") == 0) && (argc == 4) &&
        sh_parse_u32_auto(argv[2], &addr) && sh_parse_u32_auto(argv[3], &len)) {
        if (hal_dflash_verify_blank(addr, len, &blank) != HAL_OK) {
            hal_sh_print("dflash: blank check ERR\r\n");
        } else {
            hal_sh_print("dflash: 0x%08X len=%u is %s\r\n",
                         (unsigned int)addr, (unsigned int)len,
                         blank ? "BLANK" : "NOT-BLANK");
        }
        return 0;
    }

    if ((strcmp(argv[1], "read") == 0) && (argc == 4) &&
        sh_parse_u32_auto(argv[2], &addr) && sh_parse_u32_auto(argv[3], &len)) {
        if ((len == 0U) || (len > DFLASH_CMD_READ_MAX)) {
            hal_sh_print("dflash: len 1~%u\r\n", DFLASH_CMD_READ_MAX);
        } else if (hal_dflash_read(addr, buf, len) != HAL_OK) {
            hal_sh_print("dflash: read ERR\r\n");
        } else {
            dump_hex(addr, buf, len);
        }
        return 0;
    }

    if ((strcmp(argv[1], "erase") == 0) && (argc == 3) &&
        sh_parse_u32_auto(argv[2], &addr)) {
        if (hal_dflash_erase(addr) != HAL_OK) {
            hal_sh_print("dflash: erase ERR(1KB 对齐?)\r\n");
        } else {
            hal_sh_print("dflash: sector @0x%08X erased\r\n", (unsigned int)addr);
        }
        return 0;
    }

    if ((strcmp(argv[1], "write") == 0) && (argc >= 4) && (argc <= (3 + DFLASH_CMD_WRITE_MAX)) &&
        sh_parse_u32_auto(argv[2], &addr)) {
        uint32_t n = (uint32_t)(argc - 3);
        uint32_t pad;
        uint32_t i;

        /* 逐字节解析(0x 前缀按十六进制、否则十进制)，并补 0xFF 到 8 倍数 */
        pad = (8U - (n % 8U)) % 8U;
        for (i = 0U; i < (n + pad); i++) {
            uint32_t b;
            const char *s = (i < n) ? argv[3 + i] : "FF";

            if (!sh_parse_u32_auto(s, &b) || (b > 0xFFU)) {
                hal_sh_print("dflash: bad byte '%s'\r\n", s);
                return 0;
            }
            buf[i] = (uint8_t)b;
        }

        if (hal_dflash_program(addr, buf, n + pad) != HAL_OK) {
            hal_sh_print("dflash: program ERR(先 erase? 8 对齐?)\r\n");
        } else {
            hal_sh_print("dflash: %u byte(s) @0x%08X programmed\r\n",
                         (unsigned int)(n + pad), (unsigned int)addr);
        }
        return 0;
    }

    hal_sh_print("用法:\r\n"
                 "  dflash info\r\n"
                 "  dflash blank <hexaddr> <len>\r\n"
                 "  dflash read  <hexaddr> <len>\r\n"
                 "  dflash erase <hexaddr>\r\n"
                 "  dflash write <hexaddr> <b..>\r\n");
    return 0;
}

/* 注册到 shell(段注册机制, 自动挂载) */
HAL_SH_EXPORT_CMD(dflash, dflash_cmd, "dflash: info | blank/read/erase/write, addr 用 0x 十六进制");
