/**
 * @file    hal_pwm_cmd.c
 * @brief   PWM Shell 调试命令(CVM014x, PWMLITE 后端)
 * 用法:
 * pwm list              列出 cfg_pwm 表全部通道(实例/通道/pad/频率/占空比)
 * pwm set <id> <permil> 设置占空比(0~1000, 0=灭 1000=常亮)
 * pwm freq <id> <hz>    动态改频(实例级: 同实例全部通道一起变, 占空比保持)
 * pwm dump              读回各实例 PRD/通道 THR 寄存器原始值
 * 示例输出:
 * > pwm list
 * cfg_pwm table (2 entries):
 * [0] PWM_DEMO0 inst=0 ch=0 pad=0 freq=1000Hz duty=500
 * [1] PWM_DEMO1 inst=1 ch=0 pad=1 freq= 500Hz duty=250
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，删除本地 parse_u32，改用 sh_parse_u32 严格解析 id 与参数值 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "periph/cfg_pwm.h"
#include "hal_pwm.h"
#include "sh.h"
#include <string.h>
#include <stdint.h>

/** @brief pwm list — 列出全部通道(含实例归属与当前状态) */
static void pwm_cmd_list(void)
{
	uint8_t i;

	hal_sh_print("cfg_pwm table (%u entries):\r\n",
	             (unsigned int)cfg_pwm_ch_cnt);

	for (i = 0U; i < cfg_pwm_ch_cnt; i++)
	{
		uint32_t freq = 0U;

		(void)hal_pwm_get_freq(i, &freq);
		hal_sh_print("[%u] %-10s inst=%u ch=%u pad=%u freq=%uHz duty=%u\r\n",
		             (unsigned int)i, cfg_pwm_ch[i].name,
		             (unsigned int)cfg_pwm_ch[i].instance,
		             (unsigned int)cfg_pwm_ch[i].channel,
		             (unsigned int)cfg_pwm_ch[i].pad,
		             (unsigned int)freq,
		             (unsigned int)hal_pwm_get_duty(i));
	}
}

/** @brief pwm set <id> <permil> — 设置占空比 */
static void pwm_cmd_set(int id, uint32_t permil)
{
	hal_status_t rc = hal_pwm_set_duty((uint8_t)id, (uint16_t)permil);

	if (rc != HAL_OK)
	{
		hal_sh_print("pwm set: ERR %d (permil 0~1000)\r\n", (int)rc);
	}
	else
	{
		hal_sh_print("[%d] %s duty=%u\r\n", id, cfg_pwm_ch[id].name,
		             (unsigned int)permil);
	}
}

/** @brief pwm freq <id> <hz> — 动态改频(实例级) */
static void pwm_cmd_freq(int id, uint32_t hz)
{
	hal_status_t rc = hal_pwm_set_freq((uint8_t)id, hz);

	if (rc != HAL_OK)
	{
		hal_sh_print("pwm freq: ERR %d (freq 越域或未初始化)\r\n", (int)rc);
	}
	else
	{
		/* 同实例全部通道一起变, 逐通道列出结果 */
		uint8_t i;

		for (i = 0U; i < cfg_pwm_ch_cnt; i++)
		{
			if (cfg_pwm_ch[i].instance == cfg_pwm_ch[id].instance)
			{
				uint32_t f = 0U;

				(void)hal_pwm_get_freq(i, &f);
				hal_sh_print("[%u] %s freq=%uHz duty=%u\r\n",
				             (unsigned int)i, cfg_pwm_ch[i].name,
				             (unsigned int)f,
				             (unsigned int)hal_pwm_get_duty(i));
			}
		}
	}
}

/** @brief pwm dump — 读回寄存器原始值(PRD/THR, 验收对照) */
static void pwm_cmd_dump(void)
{
	uint8_t i;

	for (i = 0U; i < cfg_pwm_ch_cnt; i++)
	{
		uint32_t prd = 0U;
		uint32_t t0  = 0U;
		uint32_t t1  = 0U;
		hal_status_t rc;

		rc = hal_pwm_get_period(i, &prd);
		if (rc != HAL_OK)
		{
			hal_sh_print("[%u] %s prd ERR %d\r\n",
			             (unsigned int)i, cfg_pwm_ch[i].name, (int)rc);
			continue;
		}
		(void)hal_pwm_get_threshold(i, &t0, &t1);
		hal_sh_print("[%u] %-10s PRD=%u THR0=%u THR1=%u\r\n",
		             (unsigned int)i, cfg_pwm_ch[i].name,
		             (unsigned int)prd, (unsigned int)t0, (unsigned int)t1);
	}
}

/** @brief pwm 主命令分发: list / set / freq / dump */
static int cmd_pwm(int argc, char *argv[])
{
	if (argc < 2)
	{
		hal_sh_print("pwm list | set <id> <permil> | freq <id> <hz> | dump\r\n");
		return 0;
	}

	if (strcmp(argv[1], "list") == 0)
	{
		pwm_cmd_list();
		return 0;
	}
	if (strcmp(argv[1], "dump") == 0)
	{
		pwm_cmd_dump();
		return 0;
	}
	if ((argc >= 4) && ((strcmp(argv[1], "set") == 0) ||
	                    (strcmp(argv[1], "freq") == 0)))
	{
		uint32_t id;
		uint32_t val;

		if (!sh_parse_u32(argv[2], &id) || !sh_parse_u32(argv[3], &val) ||
		    (id >= (uint32_t)cfg_pwm_ch_cnt))
		{
			hal_sh_print("pwm: bad id/value\r\n");
			return 0;
		}
		if (argv[1][0] == 's')
		{
			pwm_cmd_set((int)id, val);
		}
		else
		{
			pwm_cmd_freq((int)id, val);
		}
		return 0;
	}

	hal_sh_print("pwm: unknown '%s'\r\n", argv[1]);
	return 0;
}

HAL_SH_EXPORT_CMD(pwm, cmd_pwm, "pwm -- pwm list | set <id> <permil> | freq <id> <hz> | dump");
