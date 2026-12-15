/**
 * @version V1.0.1
 * @file    hal_wdg_cmd.c
 * @brief   看门狗调试命令（Letter Shell）
 *
 * 命令：
 *   wdg              打印所有看门狗状态
 *   wdg feed <序号>  手动喂某一路（调试用）
 *   wdg arm <序号>   运行时启用某一路（覆盖 cfg 表 enabled=false）
 *   wdg hold <序号> on|off  暂停/恢复喂狗（台架诊断用）
 *
 * arm/hold 只用于台架验证，不改写共用配置表。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_wdg.h"
#include "periph/cfg_wdg.h"
#include "sh.h"
#include <string.h>

/* 类型名解析 */
static const char *wdg_type_name(hal_wdg_type_t type)
{
    switch ((int)type) {
    case (int)HAL_WDG_TYPE_INTERNAL: return "INTERNAL";
    case (int)HAL_WDG_TYPE_GPIO:     return "GPIO    ";
    case (int)HAL_WDG_TYPE_SPI:      return "SPI     ";
    default:                          return "UNKNOWN ";
    }
}

/**
 * @brief 手写十进制解析（不用 strtoul —— 避免拖入 C 库半主机路径）
 * @retval true 解析成功（纯数字且 < 256）
 */
static bool wdg_parse_idx(const char *s, uint8_t *out)
{
    uint8_t v = 0U;

    if ((s == NULL) || (*s == '\0')) {
        return false;
    }
    while (*s != '\0') {
        if ((*s < '0') || (*s > '9')) {
            return false;
        }
        v = (uint8_t)(v * 10U + (uint8_t)(*s - '0'));
        s++;
    }
    *out = v;
    return true;
}

/* 打印看门狗状态 */
static void wdg_show(void)
{
    uint8_t i;
    uint8_t n;

    n = hal_wdg_count();

    hal_sh_print( "\r\n[WDG] 看门狗状态 (共 %u 路):\r\n", (unsigned)n);
    hal_sh_print( "  序号  名称       类型      喂狗ms  使能\r\n");

    for (i = 0U; i < n; i++) {
        const hal_wdg_cfg_t *cfg = hal_wdg_get_cfg(i);
        hal_wdg_diag_t       dg;

        if (cfg == NULL) {
            continue;
        }

        hal_sh_print( "  [%u]   %-10s %s  %-6lu  %s\r\n",
                   (unsigned)i,
                   cfg->name,
                   wdg_type_name(cfg->type),
                   (unsigned long)cfg->feed_ms,
                   cfg->enabled ? "yes" : "no");

        /* 运行期诊断：喂狗是否真的在发生、有没有失败过、内置 WDG 配置是否回读通过。 */
        if (hal_wdg_get_diag(i, &dg) == HAL_OK) {
            hal_sh_print( "        喂狗=%lu/%lu 失败=%lu cfg=%s%s",
                       (unsigned long)dg.feed_count,
                       (unsigned long)dg.feed_try,
                       (unsigned long)dg.refresh_fail,
                       dg.cfg_ok ? "OK" : "FAIL",
                       dg.enabled ? "" : " (未启动)");

            if (dg.enabled && (cfg->type == HAL_WDG_TYPE_INTERNAL)) {
                hal_sh_print( " toval=%lu", (unsigned long)hal_wdg_get_toval(i));
            }
            if (dg.held) {
                hal_sh_print( " **HELD**(已暂停喂狗)");
            }
            hal_sh_print( "\r\n");
        }
    }
}

/* 手动喂狗命令 */
static int wdg_feed_cmd(int argc, char *argv[])
{
    uint8_t idx;

    if (argc < 3) {
        hal_sh_print( "用法: wdg feed <序号>\r\n");
        return 0;
    }

    if (!wdg_parse_idx(argv[2], &idx)) {
        hal_sh_print( "[WDG] 无效序号(需数字)\r\n");
        return 0;
    }

    if (idx >= hal_wdg_count()) {
        hal_sh_print( "[WDG] 序号超出范围(0~%u)\r\n",
                   (unsigned)(hal_wdg_count() - 1U));
        return 0;
    }

    {
        hal_status_t rc = hal_wdg_feed(idx);

        if (rc == HAL_OK) {
            hal_sh_print( "[WDG] 已手动喂路 %u\r\n", (unsigned)idx);
        } else {
            /* 喂狗失败必须如实回显 —— 假报"已喂"会让调试者误以为狗是活的 */
            hal_sh_print( "[WDG] 喂路 %u 失败 rc=%d\r\n", (unsigned)idx, (int)rc);
        }
    }
    return 0;
}

static int wdg_arm_cmd(int argc, char *argv[])
{
    uint8_t      idx;
    hal_status_t rc;

    if (argc < 3) {
        hal_sh_print( "用法: wdg arm <序号>   (仅 INTERNAL 路可武装)\r\n");
        return 0;
    }
    if (!wdg_parse_idx(argv[2], &idx) || (idx >= hal_wdg_count())) {
        hal_sh_print( "[WDG] 无效序号(范围 0~%u)\r\n",
                   (unsigned)(hal_wdg_count() - 1U));
        return 0;
    }

    rc = hal_wdg_arm(idx);

    if (rc == HAL_OK) {
        /* 报出**回读**的 TOVAL 作为自证：只说"已武装"证明不了配置真写进硬件 */
        hal_sh_print( "[WDG] 路 %u 已武装, 回读 toval=%lu ticks (期望 %lu)\r\n",
                   (unsigned)idx,
                   (unsigned long)hal_wdg_get_toval(idx),
                   (unsigned long)(hal_wdg_get_cfg(idx)->timeout_ms / 2U));
    } else if (rc == HAL_ERR_NOT_SUPPORTED) {
        hal_sh_print( "[WDG] 路 %u 非 INTERNAL：外部 WDG 上电即运行, 无需武装\r\n",
                   (unsigned)idx);
    } else {
        hal_sh_print( "[WDG] 武装路 %u 失败 rc=%d\r\n", (unsigned)idx, (int)rc);
    }
    wdg_show();
    return 0;
}

static int wdg_hold_cmd(int argc, char *argv[])
{
    uint8_t      idx;
    bool         hold;
    hal_status_t rc;

    if (argc < 4) {
        hal_sh_print( "用法: wdg hold <序号> on|off   (on=暂停喂狗)\r\n");
        return 0;
    }
    if (!wdg_parse_idx(argv[2], &idx) || (idx >= hal_wdg_count())) {
        hal_sh_print( "[WDG] 无效序号(范围 0~%u)\r\n",
                   (unsigned)(hal_wdg_count() - 1U));
        return 0;
    }

    if (strcmp(argv[3], "on") == 0) {
        hold = true;
    } else if (strcmp(argv[3], "off") == 0) {
        hold = false;
    } else {
        hal_sh_print( "[WDG] 第三参须为 on 或 off\r\n");
        return 0;
    }

    rc = hal_wdg_hold(idx, hold);
    if (rc != HAL_OK) {
        hal_sh_print( "[WDG] hold 设置失败 rc=%d\r\n", (int)rc);
        return 0;
    }

    hal_sh_print( "[WDG] 路 %u 喂狗%s\r\n", (unsigned)idx, hold ? "已暂停" : "已恢复");
    wdg_show();
    return 0;
}

/* 主命令分发 */
static int wdg_cmd(int argc, char *argv[])
{
    if ((argc >= 2) && (strcmp(argv[1], "feed") == 0)) {
        return wdg_feed_cmd(argc, argv);
    }
    if ((argc >= 2) && (strcmp(argv[1], "arm") == 0)) {
        return wdg_arm_cmd(argc, argv);
    }
    if ((argc >= 2) && (strcmp(argv[1], "hold") == 0)) {
        return wdg_hold_cmd(argc, argv);
    }
    wdg_show();
    return 0;
}

/* 注册到 shell */
HAL_SH_EXPORT_CMD(wdg, wdg_cmd,
    "watchdog: wdg / wdg feed <idx> / wdg arm <idx> / wdg hold <idx> on|off");
