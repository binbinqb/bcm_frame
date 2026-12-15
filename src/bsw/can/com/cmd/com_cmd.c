/**
 * @file    com_cmd.c
 * @brief   Com 的 Shell 命令：`com stat` / `com tx` / `com group`
 *
 * 用法：
 *   com stat                       打印收发/超时计数 + 每个 RX PDU 的状态
 *   com tx <idx> <b0> [b1 .. b7]   写入 TX 载荷（**只写缓冲，不直接发帧**）
 *   com group <id> <on|off>        开/关一个 I-PDU 组（收发一起）
 *
 * @note   **`com tx` 不造第二套发送路径**：它只调 @ref Com_UpdateTx 写缓冲，
 *         帧什么时候发仍由 Com 的调度决定（周期 PDU 按节拍、事件 PDU 还需
 *         `Com_RequestTx`）。命令面绕过调度去发帧，等于把被测对象换成命令面。
 * @note   逐 PDU 状态比聚合计数更有用：能看出"哪条断了、断了多久"（last 是
 *         HAL 的 ISR 观测时刻，不是命令执行时刻）。
 * @note   十六进制解析是手写的：`strtoul` 会触发半主机 `__rt_raise` →
 *         `_sys_exit`（与 `hal_can_cmd.c` 里同样的理由）。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：`com stat` 命令面（T11） |
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：打印拆出的 sub_fail/bus_fail/conf、新增 bad_len 与 req_cycle —— 只盯 sent 会把"全部超时失败"看成正常 |
 * | V1.2.0 | 2026-10-28 | binbina | 新增 `com tx`（写载荷）与 `com group`（I-PDU 组开关）：周期调度在板级一直没有载荷来源，`tx_confirmed` 从加入起恒为 0，本轮补上板级验证入口 |
 *
 * @ingroup bsw_com
 */

#include "com.h"
#include "periph/cfg_com.h"
#include "sh.h"

#include <stdint.h>
#include <string.h>

/** @brief 单条命令最多接受的载荷字节数（CAN 经典帧上限） */
#define COM_CMD_MAX_DLC     (8U)

/**
 * @brief 解析一个**恰好两位**的十六进制字节
 * @param[in]  s   输入串（必须长 2 且全为 hex 字符）
 * @param[out] out 解析结果
 * @return 1=成功；0=格式不符
 * @note  要求"恰好两位"是刻意的：`7` 与 `07` 含义不同（前者多半是敲错了），
 *        静默补零会让台架写出与预期不同的载荷而看不出问题。
 */
static int hex_byte(const char *s, uint8_t *out)
{
    uint8_t v = 0U;
    uint8_t i;

    if ((s == NULL) || (out == NULL)) {
        return 0;
    }
    for (i = 0U; i < 2U; i++) {
        char c = s[i];
        uint8_t d;

        if ((c >= '0') && (c <= '9')) {
            d = (uint8_t)(c - '0');
        } else if ((c >= 'a') && (c <= 'f')) {
            d = (uint8_t)((c - 'a') + 10);
        } else if ((c >= 'A') && (c <= 'F')) {
            d = (uint8_t)((c - 'A') + 10);
        } else {
            return 0;
        }
        v = (uint8_t)((v << 4) | d);
    }
    if (s[2] != '\0') {
        return 0;
    }
    *out = v;
    return 1;
}

/**
 * @brief 解析单个十进制位（TX 表下标只允许 0~9）
 * @note  表最多 10 项：再多的表本身就该拆分，不做两位数下标。
 */
static int dec_digit(const char *s, uint8_t *out)
{
    if ((s == NULL) || (out == NULL) || (s[0] < '0') || (s[0] > '9') || (s[1] != '\0')) {
        return 0;
    }
    *out = (uint8_t)(s[0] - '0');
    return 1;
}

/**
 * @brief `com tx <idx> <b0> [b1 .. b7]`：写入 TX 载荷
 * @return 0=成功；-1=参数/格式错误
 * @note   DLC 由**配置文件**决定，命令必须给够字节数；少给直接拒绝而不是补零 ——
 *         补零会造出"看起来正常但内容是错的"帧，比拒绝难查得多。
 */
static int com_cmd_tx(int argc, char *argv[])
{
    uint8_t idx;
    uint8_t buf[COM_CMD_MAX_DLC];
    uint8_t n;
    uint8_t i;
    hal_status_t rc;

    if (argc < 4) {
        hal_sh_print("com tx <idx> <b0> [b1 .. b7]   (bytes are 2-digit hex)\r\n");
        return -1;
    }
    if (dec_digit(argv[2], &idx) == 0) {
        hal_sh_print("com tx: idx must be one digit (0-9)\r\n");
        return -1;
    }

    n = (uint8_t)(argc - 3);
    if (n > COM_CMD_MAX_DLC) {
        hal_sh_print("com tx: too many bytes (%u > %u)\r\n",
                     (unsigned int)n, (unsigned int)COM_CMD_MAX_DLC);
        return -1;
    }
    for (i = 0U; i < n; i++) {
        if (hex_byte(argv[3 + i], &buf[i]) == 0) {
            hal_sh_print("com tx: bad byte '%s' (need exactly 2 hex digits)\r\n", argv[3 + i]);
            return -1;
        }
    }

    rc = Com_UpdateTx(idx, buf, n);
    if (rc != HAL_OK) {
        /* 最常见的两种原因分开说：DLC 不符（配置）与下标非法（敲错）。
         * 只回一个"失败"会让人分不清是参数问题还是表没配。 */
        hal_sh_print("com tx: failed rc=%d (dlc mismatch or bad idx)\r\n", (int)rc);
        return -1;
    }
    hal_sh_print("ok\r\n");
    return 0;
}

/**
 * @brief `com group <id> <on|off>`：开/关一个 I-PDU 组
 * @return 0=成功；-1=参数错误
 * @note  收发一起开关：本命令是给台架"隔离场景"用的（关掉周期组再跑严格增量判据），
 *        单独关收或关发没有对应需求，暂不提供 —— 需要时再扩，不要先造参数。
 */
static int com_cmd_group(int argc, char *argv[])
{
    uint8_t id;
    int on;
    hal_status_t rc;

    if (argc < 4) {
        hal_sh_print("com group <id> <on|off>\r\n");
        return -1;
    }
    if (dec_digit(argv[2], &id) == 0) {
        hal_sh_print("com group: id must be one digit (0-9)\r\n");
        return -1;
    }
    if (strcmp(argv[3], "on") == 0) {
        on = 1;
    } else if (strcmp(argv[3], "off") == 0) {
        on = 0;
    } else {
        hal_sh_print("com group: use 'on' or 'off'\r\n");
        return -1;
    }

    rc = Com_SetPduGroup(id, (on != 0), (on != 0));
    if (rc != HAL_OK) {
        hal_sh_print("com group: failed rc=%d (id out of range?)\r\n", (int)rc);
        return -1;
    }
    hal_sh_print("ok\r\n");
    return 0;
}

static int cmd_com(int argc, char *argv[])
{
    com_stats_t s;
    com_rx_state_t st;
    const cfg_com_rx_t *cfg;
    uint32_t last;
    uint8_t num = 0U;
    uint8_t i;

    if ((argc >= 2) && (argv != NULL)) {
        if (strcmp(argv[1], "tx") == 0) {
            return com_cmd_tx(argc, argv);
        }
        if (strcmp(argv[1], "group") == 0) {
            return com_cmd_group(argc, argv);
        }
        if (strcmp(argv[1], "stat") != 0) {
            hal_sh_print("com stat | com tx <idx> <hex..> | com group <id> <on|off>\r\n");
            return -1;
        }
    } else {
        hal_sh_print("com stat | com tx <idx> <hex..> | com group <id> <on|off>\r\n");
        return -1;
    }

    Com_GetStats(&s);
    /* 四个"发"的计数必须分开看：
     *   sent     = PduR 受理（还没证明上总线）
     *   sub_fail = 提交就被拒（表缺项/组关/CanIf 满）
     *   bus_fail = 受理了但确认失败（20 ms 超时/取消/Bus-Off）
     *   conf     = 确认成功（真正发出且被 ACK）
     * 只盯 sent 会把"全部超时失败"看成一切正常。 */
    hal_sh_print("com tx: sent=%u sub_fail=%u bus_fail=%u conf=%u late=%u "
                 "grp_off=%u evt_drop=%u no_data=%u req_cycle=%u\r\n",
                 (unsigned int)s.tx_sent, (unsigned int)s.tx_submit_failed,
                 (unsigned int)s.tx_bus_failed, (unsigned int)s.tx_confirmed,
                 (unsigned int)s.tx_late, (unsigned int)s.tx_group_off,
                 (unsigned int)s.tx_event_dropped, (unsigned int)s.tx_no_data,
                 (unsigned int)s.tx_request_on_periodic);
    hal_sh_print("com rx: count=%u grp_off=%u bad_len=%u unknown=%u tmo_first=%u "
                 "tmo_after=%u recovered=%u\r\n",
                 (unsigned int)s.rx_count, (unsigned int)s.rx_group_off,
                 (unsigned int)s.rx_bad_len, (unsigned int)s.rx_unknown,
                 (unsigned int)s.rx_timeout_first,
                 (unsigned int)s.rx_timeout_after, (unsigned int)s.rx_recovered);
    /* 全局 bus_fail 只能说明"有失败"。这里指出**失败最多的那一帧**（下标与 `com tx`
     * 的 idx 同一编号空间），否则周期帧一直重发、计数一直涨，现场定位不到是哪个 PDU。 */
    {
        uint8_t worst = 0U;
        uint16_t worst_n = 0U;
        if ((Com_GetWorstTx(&worst, &worst_n) == HAL_OK) && (worst != 0xFFU)) {
            hal_sh_print("com worst_tx: idx=%u fail=%u\r\n",
                         (unsigned int)worst, (unsigned int)worst_n);
        }
    }

    cfg = cfg_com_rx(&num);
    for (i = 0U; i < num; i++) {
        if (Com_GetRx(i, &st, NULL, 0U, &last) == HAL_OK) {
            hal_sh_print("com rx[%u] pdu=0x%X state=%s last=%u\r\n",
                         (unsigned int)i, (unsigned int)cfg[i].pdu,
                         (st == COM_RX_OK) ? "OK"
                         : ((st == COM_RX_TIMEOUT) ? "TIMEOUT" : "WAIT_FIRST"),
                         (unsigned int)last);
        }
    }
    return 0;
}

HAL_SH_EXPORT_CMD(com, cmd_com, "com stat | com tx <idx> <hex..> | com group <id> <on|off>");
