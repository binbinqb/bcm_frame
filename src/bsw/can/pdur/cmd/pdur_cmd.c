/**
 * @file    pdur_cmd.c
 * @brief   PduR / LSduR 的 Shell 命令：`pdur stat`
 *
 * 用法：
 *   pdur stat       打印 LSduR 分诊计数 + PduR 路由计数 + 路由组位图
 *
 * @section PDUR_CMD_WHY 为什么两个模块共用一个命令
 * 现场排障问的是同一件事："这一帧为什么没到上层"。LSduR 的 `unknown_lower`
 * 与 PduR 的 `unknown_lower/group_off/no_upper` 是同一根链条上的分段，
 * 分两个命令打会让人对不上号，合成一张表反而更快定位。
 *
 * @note 纯文本、无分配；只读统计，不改状态。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：`pdur stat` 命令面（T09） |
 *
 * @ingroup bsw_pdur
 */

#include "pdur.h"
#include "lsdur.h"
#include "periph/cfg_pdur.h"
#include "sh.h"

#include <stdint.h>
#include <string.h>

static int cmd_pdur(int argc, char *argv[])
{
    pdur_stats_t p;
    lsdur_stats_t l;
    uint8_t i;
    uint32_t mask = 0UL;

    if ((argc < 2) || (argv == NULL)) {
        hal_sh_print("pdur stat\r\n");
        return 0;
    }
    if (strcmp(argv[1], "stat") != 0) {
        hal_sh_print("pdur stat\r\n");
        return 0;
    }

    PduR_GetStats(&p);
    LsduR_GetStats(&l);

    hal_sh_print("lsdur: rx=%u unknown=%u owner_absent=%u tx_conf=%u conf_unknown=%u "
                 "conf_owner_absent=%u\r\n",
                 (unsigned int)l.rx_routed, (unsigned int)l.rx_unknown_lower,
                 (unsigned int)l.rx_owner_absent, (unsigned int)l.tx_conf_routed,
                 (unsigned int)l.tx_conf_unknown,
                 (unsigned int)l.tx_conf_owner_absent);
    hal_sh_print("pdur rx: routed=%u group_off=%u no_upper=%u unknown=%u\r\n",
                 (unsigned int)p.rx_routed, (unsigned int)p.rx_group_off,
                 (unsigned int)p.rx_no_upper, (unsigned int)p.rx_unknown_lower);
    hal_sh_print("pdur tx: req=%u acc=%u rej_group=%u rej_unknown=%u rej_lower=%u\r\n",
                 (unsigned int)p.tx_requested, (unsigned int)p.tx_accepted,
                 (unsigned int)p.tx_rejected_group, (unsigned int)p.tx_rejected_unknown,
                 (unsigned int)p.tx_rejected_lower);
    hal_sh_print("pdur tx: done=%u fail=%u unknown_conf=%u\r\n",
                 (unsigned int)p.tx_confirmed, (unsigned int)p.tx_failed,
                 (unsigned int)p.tx_unknown_conf);

    for (i = 0U; i < CFG_PDUR_GROUP_NUM; i++) {
        if (PduR_IsRoutingGroupOn(i)) {
            mask |= (1UL << i);
        }
    }
    hal_sh_print("pdur: groups=0x%X (%u groups)\r\n",
                 (unsigned int)mask, (unsigned int)CFG_PDUR_GROUP_NUM);
    return 0;
}

HAL_SH_EXPORT_CMD(pdur, cmd_pdur, "pdur stat -- LSduR/PduR routing counters");
