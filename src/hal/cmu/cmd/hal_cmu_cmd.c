/**
 * @version V1.0.1
 * @file    hal_cmu_cmd.c
 * @brief   CMU 时钟监测调试命令（Letter Shell）
 *
 * 命令：
 *   cmu              打印各监测通道状态/频率/故障
 *   cmu clear <通道> 清除某通道故障并恢复监测（pll/firc/sosc）
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_cmu.h"
#include "hal_clock.h"
#include "sh.h"
#include <string.h>

/* 通道名解析 */
static hal_cmu_ch_t cmu_parse_ch(const char *s)
{
    if (s == NULL) {
        return HAL_CMU_CH_PLL;
    }
    if (strcmp(s, "pll")  == 0) { return HAL_CMU_CH_PLL;  }
    if (strcmp(s, "firc") == 0) { return HAL_CMU_CH_FIRC; }
    if (strcmp(s, "sosc") == 0) { return HAL_CMU_CH_SOSC; }
    return HAL_CMU_CH_PLL;
}

static const char *cmu_ch_name(hal_cmu_ch_t ch)
{
    switch ((int)ch) {
    case HAL_CMU_CH_PLL:  return "PLL ";
    case HAL_CMU_CH_FIRC: return "FIRC";
    case HAL_CMU_CH_SOSC: return "SOSC";
    default:               return "?   ";
    }
}

/* 打印监测状态 */
static void cmu_show(void)
{
    uint32_t i;

    hal_sh_print( "\r\n[CMU] 时钟监测状态 (参考钟 SIRC):\r\n");
    hal_sh_print( "  通道  频率Hz    偏高  偏低\r\n");

    for (i = 0U; i < HAL_CMU_CH_NUM; i++) {
        hal_cmu_ch_t      ch   = (hal_cmu_ch_t)i;
        hal_clock_name_t  clk;
        uint32_t          freq = 0U;
        bool              hi   = false;
        bool              lo   = false;

        clk = (ch == HAL_CMU_CH_SOSC) ? HAL_CLOCK_SOSC
            : (ch == HAL_CMU_CH_FIRC) ? HAL_CLOCK_FIRC
            : HAL_CLOCK_PLL;

        hal_clock_get_freq(clk, &freq);
        /* 故障方向标志 hi/lo 已含全部信息, 综合标志不需要 */
        (void)hal_cmu_is_fault(ch, &hi, &lo, NULL);

        hal_sh_print( "  %s  %-8lu   %-4s   %-4s\r\n",
               cmu_ch_name(ch), (unsigned long)freq,
               hi ? "yes" : "no", lo ? "yes" : "no");
    }
}

/* 清除故障命令 */
static int cmu_clear_cmd(int argc, char *argv[])
{
    hal_cmu_ch_t ch;

    if (argc < 2) {
        hal_sh_print( "用法: cmu clear <pll|firc|sosc>\r\n");
        return 0;
    }

    ch = cmu_parse_ch(argv[1]);
    if (hal_cmu_clear(ch) == HAL_OK) {
        hal_sh_print( "[CMU] %s 故障已清除，监测恢复\r\n", cmu_ch_name(ch));
    } else {
        hal_sh_print( "[CMU] %s 清除失败(未初始化?)\r\n", cmu_ch_name(ch));
    }
    cmu_show();
    return 0;
}

/* 主命令分发 */
static int cmu_cmd(int argc, char *argv[])
{
    if ((argc >= 2) && (strcmp(argv[1], "clear") == 0)) {
        return cmu_clear_cmd(argc - 1, &argv[1]);
    }
    cmu_show();
    return 0;
}

/* 注册到 shell */
HAL_SH_EXPORT_CMD(cmu, cmu_cmd, "cmu clock monitor: cmu / cmu clear <pll|firc|sosc>");
