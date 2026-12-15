/**
 * @file    hal_i2c_cmd.c
 * @brief   I2C Shell 调试命令(CVM014x)
 * 命令列表:
 * i2c init [baudrate]              初始化(默认 100000Hz)
 * i2c write <slave> <reg> [d0..dN] 写寄存器(1 字节地址)
 * i2c read  <slave> <reg> <len>    读寄存器(1 字节地址, RESTART)
 * i2c rd    <slave> <len>          裸读(不发地址，直接从地址计数器读)
 * i2c probe <slave>               探测从设备是否存在
 * i2c scan                        扫描总线 0x08~0x77
 * i2c info                        显示通道状态与诊断
 * i2c deinit                      反初始化
 * 示例:
 * i2c init                        初始化 100kHz
 * i2c probe 50                    探测 0x50(AT24C128)
 * i2c write 50 00 AA BB           写 0x50 寄存器 0x00 = [0xAA, 0xBB]
 * i2c read 50 00 4                读 0x50 寄存器 0x00 共 4 字节
 * 2 字节存储地址的器件（如 AT24C128）怎么读写：
 * i2c write 50 00 10 A5 5A        发 [00 10 A5 5A] = 地址 0x0010 写 2 字节
 * i2c write 50 00 10              发 [00 10] = 设地址指针到 0x0010（不写数据）
 * i2c rd 50 2                     裸读 2 字节 → 回读校验
 * ⚠ 不能用 `i2c read 50 10 2`：它只发 1 字节地址，AT24C128 会当成高字节
 * ⇒ 实际访问 0x1000，读到的不是刚写的 0x0010。
 * i2c info                        查看诊断
 * 注意: 参数解析走 sh_parse_hex（地址/寄存器/字节，十六进制）与
 * sh_parse_u32（十进制长度/波特率），非法参数明确报错而非当 0。
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，删除本地宽松 parse_hex/parse_dec，改用 sh_parse_hex/sh_parse_u32 并校验参数范围 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_i2c.h"
#include "sh.h"
#include <string.h>
#include <stdint.h>

static int i2c_cmd_init(int argc, char *argv[])
{
    uint32_t baud = HAL_I2C_DEFAULT_BAUDRATE;
    hal_status_t st;

    if (argc >= 3) {
        if (!sh_parse_u32(argv[2], &baud)) {
            hal_sh_print( "i2c: bad baudrate '%s'\r\n", argv[2]);
            return 0;
        }
    }

    st = hal_i2c_init(&hal_i2c0, baud);
    if (st == HAL_OK) {
        hal_sh_print( "i2c init ok baud=%uHz\r\n",
                   (unsigned int)hal_i2c_get_baudrate(&hal_i2c0));
    } else {
        hal_sh_print( "i2c init fail: %d\r\n", (int)st);
    }

    return 0;
}

static int i2c_cmd_write(int argc, char *argv[])
{
    uint16_t addr;
    uint8_t reg;
    uint8_t buf[32];
    uint8_t len = 0U;
    uint32_t addr32;
    uint32_t reg32;
    int idx;
    hal_status_t st;

    if (argc < 4) {
        hal_sh_print( "i2c write <slave> <reg> [d0..dN]\r\n");
        return 0;
    }
    if (!sh_parse_hex(argv[2], &addr32) || (addr32 > 0x7FU) ||
        !sh_parse_hex(argv[3], &reg32) || (reg32 > 0xFFU)) {
        hal_sh_print( "i2c write <slave(7bit)> <reg(1B)> [d0..dN]\r\n");
        return 0;
    }
    if ((argc - 4) > (int)sizeof(buf)) {
        hal_sh_print( "i2c: too many data bytes (max %u)\r\n",
                   (unsigned int)sizeof(buf));
        return 0;
    }

    addr = (uint16_t)addr32;
    reg  = (uint8_t)reg32;

    for (idx = 4; idx < argc; idx++) {
        uint32_t b;

        if (!sh_parse_hex(argv[idx], &b) || (b > 0xFFU)) {
            hal_sh_print( "i2c: bad byte '%s'\r\n", argv[idx]);
            return 0;
        }
        buf[len] = (uint8_t)b;
        len++;
    }

    if (len == 0U) {
        /* 只有寄存器地址, 无数据 → 纯写地址(设 EEPROM 内部指针) */
        st = hal_i2c_write(&hal_i2c0, addr, &reg, 1U);
    } else {
        st = hal_i2c_mem_write(&hal_i2c0, addr, reg, buf, (uint32_t)len);
    }

    hal_sh_print( "i2c write 0x%X reg=0x%02X len=%u -> %d\r\n",
               (unsigned int)addr, (unsigned int)reg,
               (unsigned int)len, (int)st);

    return 0;
}

static int i2c_cmd_read(int argc, char *argv[])
{
    uint16_t addr;
    uint8_t reg;
    uint8_t buf[32];
    uint32_t addr32;
    uint32_t reg32;
    uint32_t len;
    uint32_t i;
    hal_status_t st;

    if (argc < 5) {
        hal_sh_print( "i2c read <slave> <reg> <len>\r\n");
        return 0;
    }
    if (!sh_parse_hex(argv[2], &addr32) || (addr32 > 0x7FU) ||
        !sh_parse_hex(argv[3], &reg32) || (reg32 > 0xFFU) ||
        !sh_parse_u32(argv[4], &len) ||
        (len == 0U) || (len > (uint32_t)sizeof(buf))) {
        hal_sh_print( "i2c read <slave(7bit)> <reg(1B)> <len 1..32>\r\n");
        return 0;
    }

    addr = (uint16_t)addr32;
    reg  = (uint8_t)reg32;

    (void)memset(buf, 0, sizeof(buf));
    st = hal_i2c_mem_read(&hal_i2c0, addr, reg, buf, len);

    hal_sh_print( "i2c read 0x%X reg=0x%02X len=%u -> %d [",
               (unsigned int)addr, (unsigned int)reg,
               (unsigned int)len, (int)st);
    for (i = 0U; i < len; i++) {
        hal_sh_print( "%02X ", (unsigned int)buf[i]);
    }
    hal_sh_print( "]\r\n");

    return 0;
}

static int i2c_cmd_rd(int argc, char *argv[])
{
    uint16_t addr;
    uint8_t buf[32];
    uint32_t addr32;
    uint32_t len;
    uint32_t i;
    hal_status_t st;

    if (argc < 4) {
        hal_sh_print( "i2c rd <slave> <len>\r\n");
        return 0;
    }
    if (!sh_parse_hex(argv[2], &addr32) || (addr32 > 0x7FU) ||
        !sh_parse_u32(argv[3], &len) ||
        (len == 0U) || (len > (uint32_t)sizeof(buf))) {
        hal_sh_print( "i2c rd <slave(7bit)> <len 1..32>\r\n");
        return 0;
    }

    addr = (uint16_t)addr32;

    (void)memset(buf, 0, sizeof(buf));
    st = hal_i2c_read(&hal_i2c0, addr, buf, len);

    hal_sh_print( "i2c rd 0x%X len=%u -> %d [",
               (unsigned int)addr, (unsigned int)len, (int)st);
    for (i = 0U; i < len; i++) {
        hal_sh_print( "%02X ", (unsigned int)buf[i]);
    }
    hal_sh_print( "]\r\n");

    return 0;
}

static int i2c_cmd_probe(int argc, char *argv[])
{
    uint16_t addr;
    uint32_t addr32;
    uint8_t dummy;
    hal_status_t st;

    if (argc < 3) {
        hal_sh_print( "i2c probe <slave>\r\n");
        return 0;
    }
    if (!sh_parse_hex(argv[2], &addr32) || (addr32 > 0x7FU)) {
        hal_sh_print( "i2c probe <slave(7bit)>\r\n");
        return 0;
    }

    addr = (uint16_t)addr32;
    st = hal_i2c_read(&hal_i2c0, addr, &dummy, 1U);

    if (st == HAL_OK) {
        hal_sh_print( "i2c probe 0x%X -> OK\r\n", (unsigned int)addr);
    } else if (st == HAL_ERR_I2C_NACK) {
        hal_sh_print( "i2c probe 0x%X -> NACK\r\n", (unsigned int)addr);
    } else {
        hal_sh_print( "i2c probe 0x%X -> err %d\r\n",
                   (unsigned int)addr, (int)st);
    }

    return 0;
}

static void i2c_cmd_scan(void)
{
    uint16_t addr;
    uint8_t dummy;
    uint8_t count = 0U;
    uint8_t col = 0U;

    hal_sh_print( "i2c scanning 0x08~0x77...\r\n");
    for (addr = 0x08U; addr <= 0x77U; addr++) {
        if (hal_i2c_read(&hal_i2c0, addr, &dummy, 1U) == HAL_OK) {
            hal_sh_print( " %02X", (unsigned int)addr);
            count++;
            col++;
            if (col >= 16U) {
                hal_sh_print( "\r\n");
                col = 0U;
            }
        }
    }
    if (col != 0U) {
        hal_sh_print( "\r\n");
    }
    hal_sh_print( "i2c scan done: %u device(s)\r\n",
               (unsigned int)count);
}

static void i2c_cmd_info(void)
{
    hal_i2c_diag_t diag;

    hal_i2c_get_diag(&hal_i2c0, &diag);
    hal_sh_print(
               "i2c baud=%uHz tx=%u rx=%u nack=%u to=%u err=%u\r\n",
               (unsigned int)hal_i2c_get_baudrate(&hal_i2c0),
               (unsigned int)diag.tx_count,
               (unsigned int)diag.rx_count,
               (unsigned int)diag.nack_count,
               (unsigned int)diag.timeout_count,
               (unsigned int)diag.error_count);
}

static int cmd_i2c(int argc, char *argv[])
{
    if (argc < 2) {
        hal_sh_print( "i2c init|write|read|rd|probe|scan|info|deinit\r\n");
        return 0;
    }

    if (strcmp(argv[1], "init") == 0) {
        i2c_cmd_init(argc, argv);
    } else if (strcmp(argv[1], "write") == 0) {
        i2c_cmd_write(argc, argv);
    } else if (strcmp(argv[1], "read") == 0) {
        i2c_cmd_read(argc, argv);
    } else if (strcmp(argv[1], "rd") == 0) {
        i2c_cmd_rd(argc, argv);
    } else if (strcmp(argv[1], "probe") == 0) {
        i2c_cmd_probe(argc, argv);
    } else if (strcmp(argv[1], "scan") == 0) {
        i2c_cmd_scan();
    } else if (strcmp(argv[1], "info") == 0) {
        i2c_cmd_info();
    } else if (strcmp(argv[1], "deinit") == 0) {
        (void)hal_i2c_deinit(&hal_i2c0);
        hal_sh_print( "i2c deinit ok\r\n");
    } else {
        hal_sh_print( "i2c: unknown '%s'\r\n", argv[1]);
    }

    return 0;
}

HAL_SH_EXPORT_CMD(i2c, cmd_i2c, "i2c -- init|write|read|rd|probe|scan|info|deinit");
