/**
 * @file    rte_cmd.c
 * @brief   RTE 命令面：`rte list` / `read` / `write` / `override` / `commit` / `stat`
 *
 * @details 命令面是**另一个写者**（角色仍是 APP；要覆盖必须显式 `override`）：
 *          - `rte write` 只记意图，提交发生在下一个任务边界（`rte commit` 仅在
 *            无活动激活时可用，裸机主循环里通常返回 `E_CONTEXT` —— 这是合同，不是缺陷）；
 *          - `rte read` 走诊断读，不受激活窗口限制；
 *          - `rte stat` 把五段结果摊开：意图拒绝 / 租期非法 / 提交 / 请求 / Com 系统统计。
 *
 * @note   不提供 `rte force`：任何绕过提交器的写入都会重新引入"影子与载荷不一致"。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：端口清单/诊断读/意图写/覆盖写/手工提交/统计 |
 *
 * @ingroup bsw_rte
 */

#include <stdint.h>
#include <string.h>

#include "rte_ext.h"
#include "com.h"        /* Com_GetStats：S5"总线观察"（系统级，不证明某次 ACK） */
#include "sh.h"

/** @brief 手写十进制解析（可带负号；逐位判溢出，非法返回 0） */
static int parse_dec(const char *s, int32_t *out)
{
    int32_t v = 0;
    uint8_t neg = 0U;
    uint8_t digits = 0U;

    if ((s == NULL) || (out == NULL) || (*s == '\0')) {
        return 0;
    }
    if (*s == '-') {
        neg = 1U;
        s++;
    }
    while (*s != '\0') {
        int32_t d;
        if ((*s < '0') || (*s > '9')) {
            return 0;
        }
        d = (int32_t)(*s - '0');
        if (v > ((INT32_MAX - d) / 10)) {
            return 0;
        }
        v = (int32_t)((v * 10) + d);
        digits = 1U;
        s++;
    }
    if (digits == 0U) {
        return 0;
    }
    *out = (neg != 0U) ? -v : v;
    return 1;
}

static const char *kind_name(uint8_t kind)
{
    switch (kind) {
    case RTE_KIND_ENUM_RAW:   return "ENUM";
    case RTE_KIND_BOOL:       return "BOOL";
    case RTE_KIND_COUNTER:    return "CNT";
    case RTE_KIND_BITSET:     return "BITS";
    case RTE_KIND_PHYS_MILLI: return "MILLI";
    default:                  return "RAW";
    }
}

/**
 * @brief RTE 五态质量名
 *
 * @warning 这里必须用 `RTE_Q_*`（T13 冻结稿 2.4 的统一五态），
 *          **不能**再用 `SIG_*` 三态：两者的数值完全不对应，
 *          混用会把 `VALID` 印成 `STALE`、`STALE` 印成 `NEVER`
 *          （T29a 板级实测踩过：`sig get` 报 STALE 而 `rte read` 报 NEVER，
 *          追了半天"质量映射丢了接收历史"，实际是打印表错了）。
 */
static const char *quality_name(uint8_t q)
{
    switch (q) {
    case (uint8_t)RTE_Q_INIT:     return "INIT";
    case (uint8_t)RTE_Q_VALID:    return "VALID";
    case (uint8_t)RTE_Q_STALE:    return "STALE";
    case (uint8_t)RTE_Q_ERROR:    return "ERROR";
    case (uint8_t)RTE_Q_DISABLED: return "DISABLED";
    default:                      return "?";
    }
}

static const char *commit_name(Rte_CommitStateType st)
{
    switch (st) {
    case RTE_COMMIT_OK:           return "OK";
    case RTE_COMMIT_PAYLOAD_ONLY: return "PAYLOAD_ONLY";
    case RTE_COMMIT_FRAME_REJECT: return "FRAME_REJECT";
    case RTE_COMMIT_WRITE_REJECT: return "WRITE_REJECT";
    default:                      return "NO_INTENT";
    }
}

static int cmd_rte_list(void)
{
    uint16_t num = 0U;
    const cfg_rte_port_t *p = cfg_rte_ports(&num);
    const cfg_rte_writer_t *w = cfg_rte_writers(NULL);

    hal_sh_print("rte ports (%u):\r\n", (unsigned)num);
    for (uint16_t i = 0U; i < num; i++) {
        /* ★ 本地端口没有"绑定"，`binding=0xFFFF` 是哨兵，不能印成 bind=65535
         *   （会被读成"非法绑定"）。统一印 `io=0xXXXX`，网络端口印 `bind=`。 */
        if (p[i].dir == (uint8_t)RTE_DIR_RX) {
            if (p[i].backend == (uint8_t)RTE_BACKEND_IOHWAB) {
                hal_sh_print("[%u] %-12s RX %-5s io=0x%04X slot=%u task=%u\r\n",
                             (unsigned)i, p[i].name, kind_name(p[i].kind),
                             (unsigned)p[i].io_id, (unsigned)p[i].slot,
                             (unsigned)p[i].task);
            } else {
                hal_sh_print("[%u] %-12s RX %-5s bind=%u slot=%u task=%u\r\n",
                             (unsigned)i, p[i].name, kind_name(p[i].kind),
                             (unsigned)p[i].binding, (unsigned)p[i].slot,
                             (unsigned)p[i].task);
            }
        } else {
            if (p[i].backend == (uint8_t)RTE_BACKEND_IOHWAB) {
                hal_sh_print("[%u] %-12s TX %-5s io=0x%04X writers=",
                             (unsigned)i, p[i].name, kind_name(p[i].kind),
                             (unsigned)p[i].io_id);
            } else {
                hal_sh_print("[%u] %-12s TX %-5s bind=%u writers=",
                             (unsigned)i, p[i].name, kind_name(p[i].kind),
                             (unsigned)p[i].binding);
            }
            for (uint8_t k = 0U; k < p[i].writer_num; k++) {
                uint16_t wi = (uint16_t)(p[i].first_writer + k);
                hal_sh_print("%s(%ums)%s", (w[wi].role == 0U) ? "APP" : "OVR",
                             (unsigned)w[wi].lease_ms,
                             (k + 1U < p[i].writer_num) ? "," : "");
            }
            hal_sh_print("\r\n");
        }
    }
    return 0;
}

static int cmd_rte_read(const char *arg)
{
    int32_t idx;
    int32_t value = 0;
    Rte_MetaType meta;
    Rte_StatusType st;

    if ((parse_dec(arg, &idx) == 0) || (idx < 0) || (idx >= (int32_t)CFG_RTE_PORT_NUM)) {
        hal_sh_print("用法: rte read <port>（0..%u）\r\n", (unsigned)(CFG_RTE_PORT_NUM - 1U));
        return -1;
    }
    st = Rte_DiagRead((Rte_PortIdType)idx, &value, &meta);
    if (st != RTE_OK) {
        hal_sh_print("rte read: rc=%d（任务未跑过或端口不是 RX）\r\n", (int)st);
        return -1;
    }
    hal_sh_print("value=%d quality=%s seq=%u cycle=%u rx_at=%u\r\n",
                 (int)value, quality_name(meta.quality), (unsigned)meta.seq,
                 (unsigned)meta.cycle, (unsigned)meta.rx_at_ms);
    return 0;
}

static int cmd_rte_write(const char *arg_idx, const char *arg_val)
{
    int32_t idx;
    int32_t value;
    Rte_TicketType ticket = 0U;
    Rte_StatusType st;

    if ((parse_dec(arg_idx, &idx) == 0) || (parse_dec(arg_val, &value) == 0) ||
        (idx < 0) || (idx >= (int32_t)CFG_RTE_PORT_NUM)) {
        hal_sh_print("用法: rte write <port> <value>\r\n");
        return -1;
    }
    st = Rte_WritePort((Rte_PortIdType)idx, value, (uint8_t)RTE_WRITER_APP, 0U, &ticket);
    if (st != RTE_OK) {
        hal_sh_print("rte write: rc=%d（%s）\r\n", (int)st,
                     (st == RTE_E_NOT_REPRESENTABLE) ? "该值无法精确反算成原始码" :
                     (st == RTE_E_RANGE) ? "超出范围/枚举未定义" :
                     (st == RTE_E_STATE) ? "已挂起" : "端口非法");
        return -1;
    }
    hal_sh_print("OK ticket=0x%08X（下一轮任务边界提交；受理≠已上总线）\r\n",
                 (unsigned)ticket);
    return 0;
}

static int cmd_rte_override(const char *arg_idx, const char *arg_val, const char *arg_ms)
{
    int32_t idx;
    int32_t value;
    int32_t ms;
    Rte_TicketType ticket = 0U;
    Rte_StatusType st;

    if ((parse_dec(arg_idx, &idx) == 0) || (parse_dec(arg_val, &value) == 0) ||
        (parse_dec(arg_ms, &ms) == 0) || (idx < 0) ||
        (idx >= (int32_t)CFG_RTE_PORT_NUM) || (ms <= 0)) {
        hal_sh_print("用法: rte override <port> <value> <lease_ms>\r\n");
        return -1;
    }
    st = Rte_WritePort((Rte_PortIdType)idx, value, (uint8_t)RTE_WRITER_OVERRIDE,
                       (uint32_t)ms, &ticket);
    if (st != RTE_OK) {
        hal_sh_print("rte override: rc=%d\r\n", (int)st);
        return -1;
    }
    hal_sh_print("OK ticket=0x%08X 租期 %d ms（到期自动回落到 APP 值）\r\n",
                 (unsigned)ticket, (int)ms);
    return 0;
}

static int cmd_rte_stat(void)
{
    uint16_t num = 0U;
    const cfg_rte_txb_t *tb = cfg_rte_txb(&num);
    com_stats_t cs;

    hal_sh_print("rte commit results (txb %u):\r\n", (unsigned)num);
    for (uint16_t i = 0U; i < num; i++) {
        Rte_CommitResultType r;
        if (Rte_GetBindingResult(i, &r) != RTE_OK) {
            continue;
        }
        hal_sh_print("  txb[%u] bind=%u seq=%u state=%s write_rc=%d req_rc=%d fail_port=%u\r\n",
                     (unsigned)i, (unsigned)tb[i].binding, (unsigned)r.payload_seq,
                     commit_name(r.state), (int)r.write_rc, (int)r.request_rc,
                     (unsigned)r.failed_port);
    }
    for (uint16_t i = 0U; i < (uint16_t)CFG_RTE_PORT_NUM; i++) {
        Rte_PortStatType s;
        if (Rte_GetPortStat((Rte_PortIdType)i, &s) != RTE_OK) {
            continue;
        }
        if ((s.rejected == 0U) && (s.bad_lease == 0U) && (s.commit_ok == 0U) &&
            (s.commit_fail == 0U) && (s.request_reject == 0U)) {
            continue;
        }
        hal_sh_print("  port[%u] rej=%u lease_err=%u ok=%u fail=%u req_rej=%u\r\n",
                     (unsigned)i, (unsigned)s.rejected, (unsigned)s.bad_lease,
                     (unsigned)s.commit_ok, (unsigned)s.commit_fail,
                     (unsigned)s.request_reject);
    }
    Com_GetStats(&cs);        /* 返回 void：拿的是系统级快照，不是"本次提交的 ACK" */
    {
        hal_sh_print("com tx: sent=%u conf=%u bus_fail=%u grp_off=%u evt_drop=%u\r\n",
                     (unsigned)cs.tx_sent, (unsigned)cs.tx_confirmed,
                     (unsigned)cs.tx_bus_failed, (unsigned)cs.tx_group_off,
                     (unsigned)cs.tx_event_dropped);
        hal_sh_print("  ⚠ Com 统计是系统观察，不能证明某次提交已获 ACK\r\n");
    }
    return 0;
}

/**
 * @brief `rte reauth <port>`：经 **RTE** 授权（不是直接调 IoHwAb）
 *
 * @details 与 `io reauth` 的区别（评审 P1-7）：RTE 路径会额外把端口置脏，
 *          让"业务当前仍然要求 ON"这件事在下一轮真的重新提交一次；
 *          `io reauth` 只解除底层闭锁，不重新提交。
 *          台架验"授权后能再点亮"必须走这一条，否则验的是另一个入口。
 */
static int cmd_rte_reauth(const char *arg)
{
    int32_t idx;
    Rte_StatusType st;

    if ((parse_dec(arg, &idx) == 0) || (idx < 0) || (idx >= (int32_t)CFG_RTE_PORT_NUM)) {
        hal_sh_print("用法: rte reauth <port>（0..%u）\r\n", (unsigned)(CFG_RTE_PORT_NUM - 1U));
        return -1;
    }
    st = Rte_ReauthorizeOutput((Rte_PortIdType)idx);
    if (st != RTE_OK) {
        hal_sh_print("rte reauth: rc=%d（%s）\r\n", (int)st,
                     (st == RTE_E_PARAM) ? "该端口不是本地输出" :
                     (st == RTE_E_STATE) ? "当前无闭锁" : "未初始化");
        return -1;
    }
    hal_sh_print("rte reauth: port[%d] 已解除闭锁并置脏（下一轮重新提交）\r\n", (int)idx);
    return 0;
}

static int cmd_rte(int argc, char *argv[])
{
    if ((argc >= 2) && (argv != NULL)) {
        if (strcmp(argv[1], "list") == 0) {
            return cmd_rte_list();
        }
        if (strcmp(argv[1], "read") == 0) {
            return cmd_rte_read((argc >= 3) ? argv[2] : NULL);
        }
        if (strcmp(argv[1], "write") == 0) {
            return cmd_rte_write((argc >= 3) ? argv[2] : NULL,
                                 (argc >= 4) ? argv[3] : NULL);
        }
        if (strcmp(argv[1], "override") == 0) {
            return cmd_rte_override((argc >= 3) ? argv[2] : NULL,
                                    (argc >= 4) ? argv[3] : NULL,
                                    (argc >= 5) ? argv[4] : NULL);
        }
        if (strcmp(argv[1], "reauth") == 0) {
            return cmd_rte_reauth((argc >= 3) ? argv[2] : NULL);
        }
        if (strcmp(argv[1], "commit") == 0) {
            Rte_StatusType st = Rte_Commit();
            if (st != RTE_OK) {
                hal_sh_print("rte commit: rc=%d（%s）\r\n", (int)st,
                             (st == RTE_E_CONTEXT) ? "有任务在激活，等它的 TaskEnd" : "未初始化");
                return -1;
            }
            hal_sh_print("OK\r\n");
            return 0;
        }
        if (strcmp(argv[1], "stat") == 0) {
            return cmd_rte_stat();
        }
    }
    hal_sh_print("rte list | read <p> | write <p> <v> | override <p> <v> <ms> | "
                 "reauth <p> | commit | stat\r\n");
    return -1;
}

HAL_SH_EXPORT_CMD(rte, cmd_rte,
                  "rte list | read <p> | write <p> <v> | override <p> <v> <ms> | commit | stat");
