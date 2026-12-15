/**
 * @file cantp_cmd.c
 * @brief CanTp 统计、测试载荷与回显命令；尚未上板验证。
 * @details 命令只调用适配器公开接口，同一通信任务执行，不新建发送路径。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 新增 cantp stat/send/echo 命令 |
 */
#include "cantp_port_bcm.h"

#include <string.h>
#include "sh.h"

/** @brief 有界十进制解析，拒绝空串、符号、尾随字符和溢出。 */
static bool cantp_decimal(const char *text, uint16_t limit, uint16_t *value)
{
    uint32_t number = 0U;
    uint8_t i;
    if ((text == NULL) || (value == NULL) || (text[0] == '\0')) {
        return false;
    }
    for (i = 0U; i < 6U; i++) {
        if (text[i] == '\0') {
            *value = (uint16_t)number;
            return true;
        }
        if ((text[i] < '0') || (text[i] > '9')) {
            return false;
        }
        number = (number * 10U) + (uint32_t)(text[i] - '0');
        if (number > limit) {
            return false;
        }
    }
    return false;
}

static int cmd_cantp(int argc, char *argv[])
{
    uint16_t sdu;
    uint16_t length;
    uint16_t seed = 0U;
    uint16_t enabled;
    uint16_t i;
    cantp_bcm_stats_t stats;
    cantp_ret_t ret;
    if ((argc == 2) && (strcmp(argv[1], "stat") == 0)) {
        CantpBcm_GetStats(&stats);
        hal_sh_print("cantp echo=%u accepted=%u busy=%u reject=%u confirmed=%u failed=%u "
                     "late=%u rx=%u loss=%u echo_sent=%u echo_drop=%u\r\n",
                     (unsigned)stats.echo_enabled, (unsigned)stats.tx_accepted,
                     (unsigned)stats.tx_busy, (unsigned)stats.tx_rejected,
                     (unsigned)stats.tx_confirmed, (unsigned)stats.tx_failed,
                     (unsigned)stats.late_confirm, (unsigned)stats.rx_routed,
                     (unsigned)stats.loss_changes, (unsigned)stats.echo_sent,
                     (unsigned)stats.echo_dropped);
        /* app_* 是"交给上层之后"的计数，原来没有消费者。stuck 尤其要看：
         * 非 0 表示上层持有请求超过 2 s 未归还，该端点会被占住（新请求全被拒）。 */
        hal_sh_print("cantp app: owner=%u delivered=%u timeout=%u stuck=%u rel_miss=%u\r\n",
                     (unsigned)stats.app_owner, (unsigned)stats.app_delivered,
                     (unsigned)stats.app_timeout, (unsigned)stats.app_stuck,
                     (unsigned)stats.app_release_miss);
        for (i = 0U; i < CANTP_BCM_SLOT_COUNT; i++) {
            hal_sh_print("cantp sdu=%u done=%u reason=%u native=%ld confirmed=%u\r\n",
                         (unsigned)i, (unsigned)stats.done[i], (unsigned)stats.last[i].reason,
                         (long)stats.last[i].lower.native_code,
                         (unsigned)stats.last[i].confirmed);
        }
        return 0;
    }
    if ((argc == 3) && (strcmp(argv[1], "echo") == 0) &&
        cantp_decimal(argv[2], 1U, &enabled)) {
        CantpBcm_EchoSet(enabled != 0U);
        return 0;
    }
    if (((argc == 4) || (argc == 5)) && (strcmp(argv[1], "send") == 0) &&
        cantp_decimal(argv[2], CANTP_BCM_SLOT_COUNT - 1U, &sdu) &&
        cantp_decimal(argv[3], CANTP_BCM_BUFFER_SIZE, &length)) {
        if ((argc == 5) && !cantp_decimal(argv[4], 255U, &seed)) {
            return -1;
        }
        ret = CantpBcm_SendPattern(sdu, length, (uint8_t)seed);
        hal_sh_print("cantp send ret=%u (accepted != confirmed)\r\n", (unsigned)ret);
        return (ret == CANTP_RET_OK) ? 0 : -1;
    }
    hal_sh_print("cantp stat | send <sdu> <len> [seed] | echo 0|1\r\n");
    return -1;
}

HAL_SH_EXPORT_CMD(cantp, cmd_cantp, "cantp stat | send <sdu> <len> [seed] | echo 0|1");
