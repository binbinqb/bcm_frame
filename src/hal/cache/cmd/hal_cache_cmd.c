/**
 * @file    hal_cache_cmd.c
 * @brief   flash 加速 cache 调试/探针 shell 命令(`cache`)
 * @author  binbina
 * @version V1.0.2
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 建立修改记录，删除本地 parse_u32，改用 sh_parse_u32_auto 统一严格解析 |
 * @ingroup hal_cache
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stddef.h>
#include <string.h>

#include "hal_cache.h"
#include "sh.h"
#include "hal_systick.h"

/**
 * probe 默认重复次数(远小于 2^32, 避免计数器溢出)
 */
#define CACHE_CMD_PROBE_DEFAULT     (10000U)

/**
 * probe 单次最大重复次数(100 万次 × ~3 周期 ≈ 数毫秒, 不阻塞 shell)
 */
#define CACHE_CMD_PROBE_MAX         (1000000U)

/* 内部辅助 */

/** @brief 打印 CTRL 位解码(把 0x1C7 这类魔数翻成人可读的位表) */
static void print_ctrl_decode(void)
{
    uint32_t c = hal_cache_ctrl_raw();

    hal_sh_print("  CTRL=0x%03X  EN=%u FLS_EN=%u PFB_EN=%u MCNT_EN=%u HCNT_EN=%u"
                 " SEC_ERM=%u DED_ERM=%u R0_MODE=%u R2_MODE=%u\r\n",
                 (unsigned int)c,
                 (unsigned int)((c >> 0) & 1U),
                 (unsigned int)((c >> 1) & 1U),
                 (unsigned int)((c >> 2) & 1U),
                 (unsigned int)((c >> 6) & 1U),
                 (unsigned int)((c >> 7) & 1U),
                 (unsigned int)((c >> 4) & 1U),
                 (unsigned int)((c >> 5) & 1U),
                 (unsigned int)((c >> 8) & 1U),
                 (unsigned int)((c >> 9) & 1U));
    hal_sh_print("  (FLS_EN 为自清脉冲位: 写 1 触发 flush 后自动归 0, "
                 "故正常形态是 0x1C5)\r\n");
}

/** @brief 状态子命令: CTRL 原值 + 位解码 + 计数器 */
static void cmd_info(void)
{
    hal_sh_print("cache: %s\r\n",
                 hal_cache_is_enabled() ? "ENABLED" : "BYPASSED");
    print_ctrl_decode();
    hal_sh_print("  HCNT=%u MCNT=%u\r\n",
                 (unsigned int)hal_cache_hit_count(),
                 (unsigned int)hal_cache_miss_count());
}

/**
 * @brief 探测子命令: 测某地址重复读的耗时(判可缓存性)
 * @param [in] addr 被测地址
 * @param [in] repeat 重复读次数
 * @note shell 的 printf 不支持 `%f`(会原样吐出 `%f`), 小数位手工拆分
 */
static void cmd_probe(uint32_t addr, uint32_t repeat)
{
    uint32_t     cyc  = 0U;
    uint32_t     hit  = 0U;
    uint32_t     miss = 0U;
    uint32_t     per;
    uint32_t     frac;
    hal_status_t st;

    st = hal_cache_probe(addr, repeat, &cyc, &hit, &miss);
    if (st != HAL_OK) {
        hal_sh_print("cache: probe ERR (addr 须 4 字节对齐, n 1~%u)\r\n",
                     CACHE_CMD_PROBE_MAX);
        return;
    }

    per  = cyc / repeat;
    frac = ((cyc % repeat) * 10U) / repeat;

    hal_sh_print("cache: probe 0x%08X n=%u -> %u.%u cyc/read (total=%u cyc)\r\n",
                 (unsigned int)addr, (unsigned int)repeat,
                 (unsigned int)per, (unsigned int)frac, (unsigned int)cyc);
    hal_sh_print("  ref: ~9=cached | ~24=DFlash bypass | ~80=PFlash bypass\r\n");
    hal_sh_print("  HCNT=%u MCNT=%u (自由运行只读, 不参与判定)\r\n",
                 (unsigned int)hit, (unsigned int)miss);
}

/**
 * @brief 裸读子命令: 直接读若干 32 位字并回显(观测"CPU 总线视角"的值)
 * @param [in] addr 起始地址(须 4 字节对齐)
 * @param [in] words 读取字数(1~64)
 */
static void cmd_rd(uint32_t addr, uint32_t words)
{
    uint32_t i;

    for (i = 0U; i < words; i++) {
        uint32_t v = *(volatile uint32_t *)(uintptr_t)(addr + (i * 4U));

        if ((i % 8U) == 0U) {
            hal_sh_print("\r\n%08X:", (unsigned int)(addr + (i * 4U)));
        }
        hal_sh_print(" %08X", (unsigned int)v);
    }
    hal_sh_print("\r\n");
}

/* 主命令分发 */

/**
 * @brief cache 主命令入口
 * @param [in] argc 参数个数(含命令名)
 * @param [in] argv 参数表
 * @return 0
 */
static int cache_cmd(int argc, char *argv[])
{
    uint32_t a;
    uint32_t b;
    hal_status_t st;

    if ((argc < 2) || (strcmp(argv[1], "info") == 0)) {
        cmd_info();
        return 0;
    }

    if (strcmp(argv[1], "cnt") == 0) {
        if ((argc == 3) && (strcmp(argv[2], "reset") == 0)) {
            hal_cache_counter_reset();
            hal_sh_print("cache: counters cleared\r\n");
        } else {
            hal_sh_print("cache: HCNT=%u MCNT=%u\r\n",
                         (unsigned int)hal_cache_hit_count(),
                         (unsigned int)hal_cache_miss_count());
        }
        return 0;
    }

    if (strcmp(argv[1], "en") == 0) {
        st = hal_cache_enable();
        hal_sh_print("cache: enable %s\r\n", (st == HAL_OK) ? "OK" : "ERR(回读不符)");
        print_ctrl_decode();
        return 0;
    }

    if (strcmp(argv[1], "dis") == 0) {
        (void)hal_cache_disable();
        hal_sh_print("cache: disabled (CTRL=0)\r\n");
        return 0;
    }

    if ((strcmp(argv[1], "region") == 0) && (argc == 4) &&
        sh_parse_u32_auto(argv[2], &a) && sh_parse_u32_auto(argv[3], &b) && (a <= 1U) && (b <= 1U)) {
        st = hal_cache_region_set((a == 1U), (b == 1U));
        hal_sh_print("cache: region r0=%u r2=%u -> %s\r\n",
                     (unsigned int)a, (unsigned int)b,
                     (st == HAL_OK) ? "OK" : "ERR");
        print_ctrl_decode();
        return 0;
    }

    if (strcmp(argv[1], "probe") == 0) {
        uint32_t n = CACHE_CMD_PROBE_DEFAULT;

        if ((argc < 3) || (argc > 4) || !sh_parse_u32_auto(argv[2], &a)) {
            hal_sh_print("cache: probe <hexaddr> [n]\r\n");
            return 0;
        }
        if (argc == 4) {
            if (!sh_parse_u32_auto(argv[3], &n) || (n == 0U) || (n > CACHE_CMD_PROBE_MAX)) {
                hal_sh_print("cache: n 1~%u\r\n", CACHE_CMD_PROBE_MAX);
                return 0;
            }
        }
        cmd_probe(a, n);
        return 0;
    }

    if ((strcmp(argv[1], "rd") == 0) && (argc >= 3) && (argc <= 4) &&
        sh_parse_u32_auto(argv[2], &a)) {
        uint32_t w = 4U;

        if (((a & 0x3UL) != 0UL) ||
            ((argc == 4) && (!sh_parse_u32_auto(argv[3], &w) || (w == 0U) || (w > 64U)))) {
            hal_sh_print("cache: rd <hexaddr(4 对齐)> [words 1~64]\r\n");
            return 0;
        }
        cmd_rd(a, w);
        return 0;
    }

    if (strcmp(argv[1], "flush") == 0) {
        hal_cache_flush_mode_t mode = HAL_CACHE_FLUSH_BY_EN_TOGGLE;

        if (argc == 3) {
            if (!sh_parse_u32_auto(argv[2], &a) || (a < 1U) || (a > 2U)) {
                hal_sh_print("cache: flush [1|2]\r\n");
                return 0;
            }
            mode = (a == 1U) ? HAL_CACHE_FLUSH_BY_EN_TOGGLE
                             : HAL_CACHE_FLUSH_BY_FLS_PULSE;
        }
        st = hal_cache_flush(mode);
        /* 打印用户视角的编号(1=EN toggle / 2=FLS pulse), 而非枚举值 0/1 */
        hal_sh_print("cache: flush [%u] -> %s\r\n",
                     (unsigned int)(mode + 1U),
                     (st == HAL_OK) ? "executed" : "ERR");
        return 0;
    }

    hal_sh_print("用法:\r\n"
                 "  cache info\r\n"
                 "  cache cnt [reset]\r\n"
                 "  cache en | dis\r\n"
                 "  cache region <r0> <r2>       (各 0|1)\r\n"
                 "  cache probe  <hexaddr> [n]   (默认 n=10000)\r\n"
                 "  cache rd     <hexaddr> [w]   (裸读, 经 cache)\r\n"
                 "  cache flush  [1|2]\r\n");
    return 0;
}

/* 注册到 shell(段注册机制, 自动挂载) */
HAL_SH_EXPORT_CMD(cache, cache_cmd, "cache: 调试/探针 info|cnt|en|dis|region|probe|flush");
