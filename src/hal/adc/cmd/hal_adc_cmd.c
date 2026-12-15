/**
 * @version V1.0.1
 * @file    hal_adc_cmd.c
 * @brief   ADC Shell 调试命令(CVM014x) — **物理通道视图**
 * 用法:
 * adc list             列出 cfg_adc 全部物理通道(**不触发转换**, 纯静态视图)
 * adc read <index>     读第 index 个通道(10 进制): raw + 引脚电压
 * adc raw  <index>     同上, 只打印原始值(0~4095)
 * 说明:
 * - `list` 只读表、不碰硬件, 用于确认"表里到底配了哪些通道";
 * - `read`/`raw` 每路现场启动一次转换并轮询完成, 拿到的是本次新值(非缓存),
 * 耗时 = 一次 ADC 转换时间(微秒量级, 不阻塞主循环);
 * - 本命令**不做分压还原**(分压是板级业务, 归 ain 绑定层):
 * 要看业务信号的还原电压/物理量, 请用 `ain list` / `ain read <idx>`。
 * 示例输出:
 * > adc list
 * cfg_adc channels (3 entries, no conversion):
 * [0] ADC0_SE13  ADC0 CH13(0xD) vref=5000mV
 * [1] ADC0_SE12  ADC0 CH12(0xC) vref=5000mV
 * [2] ADC1_SE2   ADC1 CH2(0x2)  vref=5000mV
 * > adc read 0
 * [0] ADC0_SE13 raw=2252 pin=2749mV
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "periph/cfg_adc.h"
#include "hal_adc.h"
#include "sh.h"
#include <string.h>
#include <stdint.h>

/**
 * @brief 参考电压 V → mV(整数打印用)
 * @note vref→mV 的唯一实现; 页面上另有 raw→mV 的换算, 那个走 hal_adc_raw_to_mv(), 两者别混用。
 */
static uint32_t vref_to_mv(float vref)
{
    return (uint32_t)((vref * 1000.0f) + 0.5f);
}

/** @brief adc list — 列出 cfg_adc 全部物理通道(静态, 不触发转换) */
static void adc_cmd_list(void)
{
    uint8_t i;

    hal_sh_print( "cfg_adc channels (%u entries, no conversion):\r\n",
               (unsigned int)CFG_ADC_COUNT);

    for (i = 0U; i < (uint8_t)CFG_ADC_COUNT; i++) {
        const hal_adc_ch_t *ch = CFG_ADC_CH(i);

        hal_sh_print( "[%u] %-10s ADC%u CH%u(0x%X) vref=%umV\r\n",
                   (unsigned int)i,
                   ch->name,
                   (unsigned int)ch->instance,
                   (unsigned int)ch->channel_phys,
                   (unsigned int)ch->channel_phys,
                   (unsigned int)vref_to_mv(ch->vref));
    }
}

/**
 * @brief adc read <index> — 读单个物理通道并打印(raw + 引脚电压)
 * @param idx cfg_adc 表下标(10 进制)
 */
static void adc_cmd_read(uint32_t idx)
{
    const hal_adc_ch_t *ch;
    uint16_t raw;

    if (idx >= (uint32_t)CFG_ADC_COUNT) {
        hal_sh_print( "adc: index %u out of range (0~%u)\r\n",
                   (unsigned int)idx, (unsigned int)(CFG_ADC_COUNT - 1U));
        return;
    }

    ch = CFG_ADC_CH(idx);
    if (hal_adc_read_raw(ch->instance, ch->channel_phys, &raw) != HAL_OK) {
        hal_sh_print( "[%u] %s read ERR\r\n", (unsigned int)idx, ch->name);
        return;
    }

    hal_sh_print( "[%u] %s raw=%4u pin=%4umV\r\n",
               (unsigned int)idx, ch->name,
               (unsigned int)raw,
               (unsigned int)hal_adc_raw_to_mv(raw, ch->vref));
}

/**
 * @brief adc raw <index> — 只返回原始值
 * @param idx cfg_adc 表下标(10 进制)
 */
static void adc_cmd_raw(uint32_t idx)
{
    const hal_adc_ch_t *ch;
    uint16_t raw;

    if (idx >= (uint32_t)CFG_ADC_COUNT) {
        hal_sh_print( "adc: index %u out of range (0~%u)\r\n",
                   (unsigned int)idx, (unsigned int)(CFG_ADC_COUNT - 1U));
        return;
    }

    ch = CFG_ADC_CH(idx);
    if (hal_adc_read_raw(ch->instance, ch->channel_phys, &raw) == HAL_OK) {
        hal_sh_print( "[%u] %s = %u\r\n",
                   (unsigned int)idx, ch->name, (unsigned int)raw);
    } else {
        hal_sh_print( "[%u] %s read ERR\r\n", (unsigned int)idx, ch->name);
    }
}

/**
 * @brief adc 主命令分发: list / read / raw
 * @param argc 参数个数(含命令名)
 * @param argv 参数数组
 * @note 下标解析一律走 @ref hal_sh_parse_u32 —— 非数字要明确报错, 不能静默当成 0(否则 `adc read abc` 会悄悄读第 0 路还不报错)。
 */
static int cmd_adc(int argc, char *argv[])
{
    if (argc < 2) {
        hal_sh_print( "adc list | read <idx> | raw <idx>\r\n");
        return 0;
    }

    if (strcmp(argv[1], "list") == 0) {
        adc_cmd_list();
        return 0;
    }

    /* read / raw 都要下标: 缺参、参数非数字分别提示, 不与"未知子命令"混为一谈 */
    if ((strcmp(argv[1], "read") == 0) || (strcmp(argv[1], "raw") == 0)) {
        uint32_t idx;

        if (argc < 3) {
            hal_sh_print( "adc %s needs <idx>\r\n", argv[1]);
            return 0;
        }

        if (!hal_sh_parse_u32(argv[2], &idx)) {
            hal_sh_print( "adc: '%s' is not an index\r\n", argv[2]);
            return 0;
        }

        if (strcmp(argv[1], "read") == 0) {
            adc_cmd_read(idx);
        } else {
            adc_cmd_raw(idx);
        }
        return 0;
    }

    hal_sh_print( "adc: unknown '%s'\r\n", argv[1]);

    return 0;
}

HAL_SH_EXPORT_CMD(adc, cmd_adc, "adc -- adc list | read <idx> | raw <idx>");
