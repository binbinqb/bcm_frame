/**
 * @version V1.0.1
 * @file    hal_reset_cmd.c
 * @brief   复位管理 shell 调试命令（只看状态与执行复位动作，不含业务逻辑）
 *
 * 用法：
 *   rst             查看本次复位主原因与各源置位状态
 *   rst clear       清除硬件 sticky 标志（诊断上报后清理）
 *   rst swreset     整机软复位（复位后 shell 重启，可再执行 rst 验证）
 *   rst mod <name>  外设软复位（uart2 / can0 / adc0 ...）
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_reset.h"
#include "sh.h"
#include <string.h>

/* ! 外设模块名称表（下标 = hal_reset_module_t, 与 hal_reset.h 顺序一致） */
static const char *const s_mod_name[HAL_RESET_MOD_NUM] = {
    "can0", "can1", "can2", "can3",             /* CAN0~3   */
    "adc0", "adc1", "pdb0", "pdb1",             /* ADC/PDB  */
    "uart0", "uart1", "uart2", "uart3",         /* UART0~3  */
    "spi0", "spi1", "spi2", "spi3",             /* SPI0~3   */
    "i2c",                                      /* I2C      */
    "porta", "portb", "portc", "portd", "porte", /* PORT    */
    "fls", "dma", "ewm", "mft0"                 /* 其它     */
};

/** @brief 按名称查外设模块下标, 找不到返回 HAL_RESET_MOD_NUM */
static hal_reset_module_t find_mod(const char *name)
{
    uint32_t i;     /* 计数用整型: 枚举仅表取值集合, 不做计数(MISRA) */

    for (i = 0U; i < (uint32_t)HAL_RESET_MOD_NUM; i++) {
        if (strcmp(name, s_mod_name[i]) == 0) {
            return (hal_reset_module_t)i;
        }
    }
    return HAL_RESET_MOD_NUM;
}

/** @brief 显示本次复位主原因 + 各源置位状态（"看"） */
static void show_cause(void)
{
    uint32_t          i;        /* 计数用整型: 枚举仅表取值集合, 不做计数(MISRA) */
    hal_reset_cause_t primary = hal_reset_get_cause();
    bool              caused;

    hal_sh_print( "reset cause: %s\r\n", hal_reset_cause_str(primary));
    for (i = 0U; i < (uint32_t)HAL_RESET_CAUSE_NUM; i++) {
        /* init 前提已由 rst 命令入口保证, 此处查询只会成功 */
        (void)hal_reset_is_caused((hal_reset_cause_t)i, &caused);
        hal_sh_print( "  %-11s  %s\r\n",
                   hal_reset_cause_str((hal_reset_cause_t)i),
                   caused ? "CAUSED" : "-");
    }
}

/** @brief rst 主命令 */
static int shell_rst(int argc, char *argv[])
{
    if (argc < 2) {
        /* 用法说明首行即"rst — show reset cause": 无参时先兑现它, 再列其余子命令 */
        show_cause();
        hal_sh_print(
            "用法:\r\n"
            "  rst clear             — clear sticky flags\r\n"
            "  rst swreset           — software reset (NVIC_SystemReset)\r\n"
            "  rst mod <name>        — reset one peripheral\r\n");
        return 0;
    }

    if (strcmp(argv[1], "clear") == 0) {
        if (hal_reset_clear_cause() == HAL_OK) {
            hal_sh_print( "rst: sticky flags cleared\r\n");
        } else {
            hal_sh_print( "rst: clear failed (not init?)\r\n");
        }
        return 0;
    }

    if (strcmp(argv[1], "swreset") == 0) {
        hal_sh_print( "rst: software reset now...\r\n");
        hal_reset_system();         /* 不复返: 复位后 shell 重新启动 */
        return 0;
    }

    if ((strcmp(argv[1], "mod") == 0) && (argc >= 3)) {
        hal_reset_module_t mod = find_mod(argv[2]);
        if (mod == HAL_RESET_MOD_NUM) {
            hal_sh_print( "rst: unknown module '%s'\r\n", argv[2]);
            return 0;
        }
        if (hal_reset_module(mod) == HAL_OK) {
            hal_sh_print( "rst: module %s reset ok\r\n", argv[2]);
        } else {
            hal_sh_print( "rst: module %s reset failed\r\n", argv[2]);
        }
        return 0;
    }

    hal_sh_print( "rst: invalid arg '%s'\r\n", argv[1]);

    return 0;}

HAL_SH_EXPORT_CMD(rst, shell_rst, "rst -- reset cause & sw reset");
