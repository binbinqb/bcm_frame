/**
 * @file    canif_cmd.c
 * @brief   CanIf 的 Shell 命令：`canif list | send <pdu> [d0..d7] | stat`
 *
 * @details 存在的唯一理由是**台架可观测**：M1 的验收是"一条 PDU 受理→终态"，
 *          如果没有一个不改代码就能发起发送、又能看到终态计数的入口，
 *          这条验收就只能靠临时改 `main` —— 那种证据无法重复。
 *
 * @section CANIF_CMD_SCOPE 边界
 * - 本命令**走 CanIf**（`CanIf_Transmit`），不是绕过去调 `hal_can_send`。
 *   想单独测驱动层，用 `can send`（它打的是 `hal_can` 的通道命令面）。
 * - `canif send` 的载荷默认 `00 01 02 …`（第 i 字节 = i），便于在示波器/Kvaser 上一眼认出。
 * - 长度固定取配置表的 DLC —— 本命令**不提供变长**，因为 CanIf 要求长度恰好等于 DLC，
 *   放开变长会让台架结果与产品路径不一致。
 *
 * @note   输出为纯文本，不引入 JSON（同 `hal_can_cmd.c` 的理由：无堆、上位机好解析）。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | V1.0.0 | 2026-10-27 | binbina | 首版（T07）：list / send / stat，供 M1 台架验收 |
 * | V1.1.0 | 2026-10-27 | binbina | 评审 F6-03：`canif_parse` 在**乘加之前**判溢出（旧实现先算后查，`send 4294967296` 回绕成 0 后真的往 PDU 0 发帧）；补 `<stdint.h>` 取 `INT32_MAX` |
 * | V1.2.0 | 2026-10-28 | binbina | `canif stat` 补打 `drop_offline`/`drop_stale` 两个丢弃原因计数（原结构体里有但 shell 看不见，Bus-Off 台架无法在板上观测 M1 欠项） |
 *
 * @ingroup canif
 */

#include "canif.h"
#include "sh.h"          /* hal_sh_print / HAL_SH_EXPORT_CMD */

#include <stdint.h>      /* INT32_MAX —— parse 的溢出判据 */
#include <string.h>

/** @brief 解析十进制/十六进制无符号数（同 hal_can_cmd 的手写实现，避免 strtoul 半主机）
 *  @param[in] s    待解析串（可带 `0x`/`0X` 前缀；空串与非法字符一律拒绝）
 *  @param[in] base 进制（10 或 16）
 *  @return 解析值（>= 0）；-1 表示非法或**溢出**
 *
 *  @details ★ **乘加之前先判范围**：命令从串口就能到，
 *           `canif send 4294967296` 若直接算会回绕成 0，然后通过随后的
 *           "pdu < 上限"检查，**真的会往 PDU 0 发一帧**；
 *           十六进制载荷同理（评审 F6-03 用 MSVC 复现两种输入）。
 *           C 的有符号溢出本身是 UB，不能指望各编译器表现一致，
 *           所以必须在运算前拒绝，而不是算完再比。
 *  @note   解析值上限 = INT32_MAX（调用方的合法范围都远小于它）。
 */
static int32_t canif_parse(const char *s, int32_t base)
{
    int32_t v = 0;
    int32_t d = 0;

    if (s == NULL) {
        return -1;
    }
    if ((s[0] == '0') && ((s[1] == 'x') || (s[1] == 'X'))) {
        base = 16;
        s += 2;
    }
    while (*s != '\0') {
        int32_t c = -1;

        if ((*s >= '0') && (*s <= '9')) {
            c = *s - '0';
        } else if ((*s >= 'a') && (*s <= 'f')) {
            c = *s - 'a' + 10;
        } else if ((*s >= 'A') && (*s <= 'F')) {
            c = *s - 'A' + 10;
        } else {
            return -1;
        }
        if (c >= base) {
            return -1;
        }
        /* ★ 溢出检查必须在 `v * base + c` **之前**：
         *   判据 v > (INT32_MAX - c) / base，等价于 v*base + c <= INT32_MAX，
         *   且全程只用不会溢出的中间量。 */
        if (v > ((INT32_MAX - c) / base)) {
            return -1;
        }
        v = (v * base) + c;
        d++;
        s++;
    }
    return (d == 0) ? -1 : v;
}

/** @brief `canif list`：TX PDU 属性 + 当前状态 + FIFO 水位 */
static void canif_cmd_list(void)
{
    uint8_t i;
    uint8_t n = CanIf_GetTxCount();

    hal_sh_print("canif tx pdus (%u):\r\n", (unsigned int)n);
    for (i = 0U; i < n; i++) {
        canif_tx_info_t info;
        canif_tx_state_t st = CANIF_TX_IDLE;
        uint8_t q = 0U;

        if (CanIf_GetTxInfo((canif_pdu_id_t)i, &info) != HAL_OK) {
            continue;
        }
        (void)CanIf_GetTxState((canif_pdu_id_t)i, &st, &q);
        hal_sh_print("[%u] id=0x%X %s ch=%u dlc=%u buf=%u link=%u state=%s q=%u\r\n",
                     (unsigned int)i,
                     (unsigned int)info.id,
                     (info.id_type == (uint8_t)HAL_CAN_ID_EXT) ? "ext" : "std",
                     (unsigned int)info.controller,
                     (unsigned int)info.dlc,
                     (unsigned int)info.buf_depth,
                     (unsigned int)info.link,
                     (st == CANIF_TX_IN_FLIGHT) ? "INFLIGHT"
                                                : ((st == CANIF_TX_QUEUED) ? "QUEUED" : "IDLE"),
                     (unsigned int)q);
    }
}

/**
 * @brief `canif send <pdu> [d0 .. d7]`
 * @param argc 参数个数（argv[2] = pdu 下标；argv[3..] = 载荷，可省略）
 * @param argv 参数
 * @note  省略载荷时填 `00 01 02 …`；给定字节数必须等于该 PDU 的 DLC。
 */
static void canif_cmd_send(int argc, char *argv[])
{
    canif_tx_info_t info;
    uint8_t data[HAL_CAN_MAX_DLC];
    int32_t pdu;
    int32_t given;
    uint8_t i;
    hal_status_t rc;

    if (argc < 3) {
        hal_sh_print("usage: canif send <pdu> [d0..d7]\r\n");
        return;
    }
    pdu = canif_parse(argv[2], 10);
    if ((pdu < 0) || (pdu >= (int32_t)CanIf_GetTxCount())) {
        hal_sh_print("canif: pdu out of range\r\n");
        return;
    }
    if (CanIf_GetTxInfo((canif_pdu_id_t)pdu, &info) != HAL_OK) {
        hal_sh_print("canif: pdu info failed\r\n");
        return;
    }

    for (i = 0U; i < info.dlc; i++) {
        data[i] = i;                            /* 默认指纹：第 i 字节 = i */
    }
    given = argc - 3;
    if ((given > 0) && (given != (int32_t)info.dlc)) {
        hal_sh_print("canif: pdu %d needs %u bytes\r\n",
                     (int)pdu, (unsigned int)info.dlc);
        return;
    }
    for (i = 0U; i < (uint8_t)given; i++) {
        int32_t v = canif_parse(argv[3 + i], 16);

        if ((v < 0) || (v > 0xFF)) {
            hal_sh_print("canif: bad byte '%s'\r\n", argv[3 + i]);
            return;
        }
        data[i] = (uint8_t)v;
    }

    rc = CanIf_Transmit((canif_pdu_id_t)pdu, data, info.dlc);
    hal_sh_print("canif send %d -> %d (%s)\r\n", (int)pdu, (int)rc,
                 (rc == HAL_OK) ? "accepted"
                                : ((rc == HAL_ERR_CAN_TX_FULL) ? "tx_full"
                                                               : "error"));
}

/** @brief `canif stat`：把 18 个计数逐行打出（"发不出去"能一眼定位到哪一步） */
static void canif_cmd_stat(void)
{
    canif_stats_t s;

    (void)memset(&s, 0, sizeof(s));
    CanIf_GetStats(&s);
    hal_sh_print("tx: acc=%u direct=%u buf=%u rej=%u peak=%u\r\n",
                 (unsigned int)s.tx_accepted, (unsigned int)s.tx_direct,
                 (unsigned int)s.tx_buffered, (unsigned int)s.tx_rejected,
                 (unsigned int)s.tx_peak);
    hal_sh_print("tx: done=%u fail=%u cancel=%u stale=%u idmis=%u untracked=%u\r\n",
                 (unsigned int)s.tx_confirmed, (unsigned int)s.tx_failed,
                 (unsigned int)s.tx_cancelled, (unsigned int)s.tx_stale_token,
                 (unsigned int)s.tx_id_mismatch, (unsigned int)s.tx_untracked);
    /* 丢弃原因单列一行：offline=控制器不可用（未启动/bus-off）时整队终结；
     * stale=跨停机的陈旧排队（启动世代变化）。两个都是"丢了但没有静默"的证据，
     * 台架（Bus-Off 短接场景）与现场排障都靠它们区分"离线丢弃"与"总线失败"。 */
    hal_sh_print("tx: drop_offline=%u drop_stale=%u\r\n",
                 (unsigned int)s.tx_dropped_offline, (unsigned int)s.tx_dropped_stale);
    hal_sh_print("rx: acc=%u no_hrh=%u unmatched=%u bad_dlc=%u no_link=%u\r\n",
                 (unsigned int)s.rx_accepted, (unsigned int)s.rx_no_hrh,
                 (unsigned int)s.rx_unmatched, (unsigned int)s.rx_bad_dlc,
                 (unsigned int)s.rx_no_link);
}

/**
 * @brief canif 主命令分发
 * @param argc 参数个数(含命令名)
 * @param argv 参数数组
 * @return 恒 0
 */
static int cmd_canif(int argc, char *argv[])
{
    if (argc < 2) {
        hal_sh_print("canif list | send <pdu> [d0..d7] | stat\r\n");
        return 0;
    }
    if (strcmp(argv[1], "list") == 0) {
        canif_cmd_list();
    } else if (strcmp(argv[1], "send") == 0) {
        canif_cmd_send(argc, argv);
    } else if (strcmp(argv[1], "stat") == 0) {
        canif_cmd_stat();
    } else {
        hal_sh_print("canif: unknown '%s'\r\n", argv[1]);
    }
    return 0;
}

HAL_SH_EXPORT_CMD(canif, cmd_canif, "canif -- list|send <pdu>|stat (CanIf PDU path)");
