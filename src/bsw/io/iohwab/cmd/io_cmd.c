/**
 * @file    io_cmd.c
 * @brief   本地 I/O 命令面（台架诊断用）
 *
 * @details 提供：列表/读值/输出状态/故障注入/重新授权/统计。
 *
 * @section IO_CMD_INJECT 故障注入的性质（必须说清）
 *          `io fault <name> <1|2>` 注入的是"**检测到故障**"这个事件，走
 *          `IoHwAb_InjectFault` → 完整的 `on_fault()` 路径（按 `diag_action_*`
 *          强制安全值 + 闭锁 + 代际++）。
 *
 *          **它验证的是软件路径**（事件消费、关断、闭锁、禁止重放、重新授权），
 *          **不能**证明硬件检测与时延 —— 那只证明"如果硬件报了故障，软件会正确处理"。
 *          不要在验收记录里写成"短路保护已验证"（见设计 §8）。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @ingroup bsw_io
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：list/read/out/fault/reauth/stat |
 * | V1.0.1 | 2026-10-30 | binbina | `stat` 增加 `busy`（MUX 组让出次数）："饿着"和"没坏"必须能分开看 |
 * | V1.1.0 | 2026-10-30 | binbina | 新增 `mux`：每组 turn/pick/due/last/served/rounds/defer（只读，不提供手动选通） |
 */

#include <stdint.h>
#include <string.h>

#include "iohwab.h"
#include "periph/cfg_io.h"
#include "sh.h"

/** @brief 质量名（只给命令面） */
static const char *q_name(uint8_t q)
{
    switch (q) {
    case (uint8_t)IOHWAB_Q_INIT:     return "INIT";
    case (uint8_t)IOHWAB_Q_VALID:    return "VALID";
    case (uint8_t)IOHWAB_Q_STALE:    return "STALE";
    case (uint8_t)IOHWAB_Q_ERROR:    return "ERROR";
    case (uint8_t)IOHWAB_Q_DISABLED: return "DISABLED";
    default:                          return "?";
    }
}

/** @brief 输出状态名 */
static const char *st_name(uint8_t s)
{
    switch (s) {
    case (uint8_t)IOHWAB_OUT_UNKNOWN:   return "UNKNOWN";
    case (uint8_t)IOHWAB_OUT_REQUESTED: return "REQUESTED";
    case (uint8_t)IOHWAB_OUT_APPLIED:   return "APPLIED";
    case (uint8_t)IOHWAB_OUT_LOCKED:    return "LOCKED";
    default:                             return "?";
    }
}

/** @brief 诊断名 */
static const char *diag_name(uint8_t d)
{
    switch (d) {
    case 1U: return "SHORT_GND";
    case 2U: return "OPEN";
    case 3U: return "INTERNAL";
    default: return "-";
    }
}

/** @brief 方向名 */
static const char *dir_name(uint8_t d)
{
    switch (d) {
    case (uint8_t)CFG_IO_DIR_DI: return "DI";
    case (uint8_t)CFG_IO_DIR_DO: return "DO";
    case (uint8_t)CFG_IO_DIR_AI: return "AI";
    default:                      return "?";
    }
}

/** @brief 名字 → 信号 ID（命令面用；找不到返回 0xFFFF） */
static uint16_t find_by_name(const char *name)
{
    uint16_t num = 0U;
    uint16_t i;

    if (name == NULL) {
        return 0xFFFFU;
    }
    (void)cfg_io_signals(&num);
    for (i = 0U; i < num; i++) {
        const char *n = cfg_io_signals(NULL)[i].name;

        if ((n != NULL) && (strcmp(n, name) == 0)) {
            return cfg_io_signals(NULL)[i].id;
        }
    }
    return 0xFFFFU;
}

/* ── io list ─────────────────────────────────────────────────── */
static int cmd_io_list(void)
{
    uint16_t num = 0U;
    uint16_t i;

    (void)cfg_io_signals(&num);
    if (num == 0U) {
        hal_sh_print("io: 信号表为空\r\n");
        return -1;
    }
    hal_sh_print("id     name          dir kind  q        value    sampled   seq\r\n");
    for (i = 0U; i < num; i++) {
        const cfg_io_signal_t *c = &cfg_io_signals(NULL)[i];

        if (c->dir == (uint8_t)CFG_IO_DIR_DO) {
            /* ★ 输出没有"采样"，别打 `q=INIT`：那会被读成"还没采到"，
             *   而真相是"不适用"。输出的意思是 值=已执行值、seq=已执行序号。 */
            iohwab_out_status_t st;

            (void)memset(&st, 0, sizeof(st));
            if (IoHwAb_GetOutputStatus(c->id, &st) != HAL_OK) {
                continue;
            }
            hal_sh_print("0x%04X %-13s %-3s %-5s %-8s %-8d %-9s %u\r\n",
                         (unsigned)c->id, c->name, dir_name(c->dir),
                         (c->kind == (uint8_t)CFG_IO_KIND_BOOL) ? "BOOL" : "MILLI",
                         st_name(st.state), (int)st.applied_value, "-",
                         (unsigned)st.applied_seq);
        } else {
            iohwab_sample_t s;

            (void)memset(&s, 0, sizeof(s));
            if (IoHwAb_Read(c->id, &s) != HAL_OK) {
                continue;
            }
            hal_sh_print("0x%04X %-13s %-3s %-5s %-8s %-8d %-9u %u\r\n",
                         (unsigned)c->id, c->name, dir_name(c->dir),
                         (c->kind == (uint8_t)CFG_IO_KIND_BOOL) ? "BOOL" : "MILLI",
                         q_name(s.quality), (int)s.value, (unsigned)s.sampled_at_ms,
                         (unsigned)s.seq);
        }
    }
    return 0;
}

/* ── io read <name> ──────────────────────────────────────────── */
static int cmd_io_read(const char *name)
{
    uint16_t id = find_by_name(name);
    iohwab_sample_t s;

    if (id == 0xFFFFU) {
        hal_sh_print("io read: 没有信号 %s\r\n", (name != NULL) ? name : "(null)");
        return -1;
    }
    {
        /* ★ 输出没有"采样值"：读回来的是输入侧运行字段，写输出不更新它。
         *   在这里直接拒绝，比返回一个永远不变的值更不容易被误读。 */
        uint16_t n = 0U;
        uint16_t k;
        (void)cfg_io_signals(&n);
        for (k = 0U; k < n; k++) {
            if ((cfg_io_signals(NULL)[k].id == id) &&
                (cfg_io_signals(NULL)[k].dir == (uint8_t)CFG_IO_DIR_DO)) {
                hal_sh_print("io read: %s 是输出，请用 `io out %s`\r\n", name, name);
                return -1;
            }
        }
    }
    (void)memset(&s, 0, sizeof(s));
    if (IoHwAb_Read(id, &s) != HAL_OK) {
        hal_sh_print("io read: 读取失败（未初始化？）\r\n");
        return -1;
    }
    hal_sh_print("%s: value=%d q=%s err=%u sampled=%u seq=%u\r\n",
                 name, (int)s.value, q_name(s.quality), (unsigned)s.last_error,
                 (unsigned)s.sampled_at_ms, (unsigned)s.seq);
    return 0;
}

/* ── io out <name>：输出状态 ─────────────────────────────────── */
static int cmd_io_out(const char *name)
{
    uint16_t id = find_by_name(name);
    iohwab_out_status_t st;

    if (id == 0xFFFFU) {
        hal_sh_print("io out: 没有信号 %s\r\n", (name != NULL) ? name : "(null)");
        return -1;
    }
    (void)memset(&st, 0, sizeof(st));
    if (IoHwAb_GetOutputStatus(id, &st) != HAL_OK) {
        hal_sh_print("io out: %s 不是输出信号\r\n", name);
        return -1;
    }
    hal_sh_print("%s: state=%s diag=%s gen=%u val=%d req=%u applied=%u supp=%u "
                 "forced_at=%u err=%u\r\n",
                 name, st_name(st.state), diag_name(st.diag), (unsigned)st.fault_generation,
                 (int)st.applied_value, (unsigned)st.request_seq, (unsigned)st.applied_seq,
                 (unsigned)st.suppressed, (unsigned)st.forced_at_ms,
                 (unsigned)st.last_error);
    return 0;
}

/* ── io fault <name> <1=短路|2=开路> ─────────────────────────── */
static int cmd_io_fault(const char *name, const char *diag_s)
{
    uint16_t id = find_by_name(name);
    uint16_t d;
    hal_status_t rc;

    if ((id == 0xFFFFU) || (diag_s == NULL)) {
        hal_sh_print("用法: io fault <name> <1=短路 2=开路>\r\n");
        return -1;
    }
    d = (uint16_t)(diag_s[0] - '0');
    rc = IoHwAb_InjectFault(id, (uint8_t)d);
    if (rc == HAL_ERR_PARAM) {
        hal_sh_print("io fault: 注入被拒（该信号不是输出）\r\n");
        return -1;
    }
    if (rc != HAL_OK) {
        /* ★ 关断写失败必须报失败：以前这里一律打印"已强制安全"，
         *   灯还亮着而命令面说成功（评审 P1-1）。 */
        hal_sh_print("io fault: %s 注入 %s 但**关断失败**（rc=%d）——输出执行未知，"
                     "闭锁仍有效；用 `io out %s` 看 err=\r\n",
                     name, diag_name((uint8_t)d), (int)rc, name);
        return -1;
    }
    hal_sh_print("io fault: %s 注入 %s —— 已走故障路径（动作=%s，代际+1）\r\n",
                 name, diag_name((uint8_t)d),
                 (d == 1U) ? "强制安全+闭锁" : "保持输出（只记诊断）");
    return 0;
}

/* ── io reauth <name> ───────────────────────────────────────── */
static int cmd_io_reauth(const char *name)
{
    uint16_t id = find_by_name(name);
    hal_status_t rc;

    if (id == 0xFFFFU) {
        hal_sh_print("io reauth: 没有信号 %s\r\n", (name != NULL) ? name : "(null)");
        return -1;
    }
    rc = IoHwAb_ReauthorizeOutput(id);
    if (rc != HAL_OK) {
        hal_sh_print("io reauth: 当前无闭锁或不是输出（rc=%d）\r\n", (int)rc);
        return -1;
    }
    hal_sh_print("io reauth: %s 已解除闭锁（代际保留，业务可看 fault_generation）\r\n", name);
    return 0;
}

/* ── io stat ────────────────────────────────────────────────── */
static int cmd_io_stat(void)
{
    iohwab_stats_t s;

    (void)memset(&s, 0, sizeof(s));
    IoHwAb_GetStats(&s);
    hal_sh_print("sampled=%u sample_err=%u debounce_rej=%u stale=%u busy=%u\r\n",
                 (unsigned)s.sampled, (unsigned)s.sample_err,
                 (unsigned)s.debounce_rej, (unsigned)s.stale,
                 (unsigned)s.sample_busy);
    hal_sh_print("write_req=%u writes=%u suppressed=%u write_err=%u faults=%u reauth=%u\r\n",
                 (unsigned)s.write_req, (unsigned)s.writes, (unsigned)s.suppressed,
                 (unsigned)s.write_err, (unsigned)s.faults, (unsigned)s.reauth);
    return 0;
}

/**
 * @brief `io mux`：MUX 组扫描调度快照
 *
 * @note  为什么值得单独一条命令：扫描是否**公平**从外部看不出来。
 *        某一路 STALE 时，分不清是器件坏了、还是它一直没轮到；
 *        `pick/turn/due/defer` 三个数放在一起才说明"轮到谁、谁在等"。
 * @note  只读，**不提供 `mux select`**：手动改选通会绕开调度与 settle 合同，
 *        属于调试口最容易被误用的那种"方便功能"。
 */
static int cmd_io_mux(void)
{
    uint8_t gid;
    uint8_t printed = 0U;

    for (gid = 0U; gid < 8U; gid++) {
        iohwab_mux_stat_t st;

        if (IoHwAb_GetMuxStat(gid, &st) != HAL_OK) {
            break;
        }
        if (printed == 0U) {
            hal_sh_print("gid turn pick due last served  rounds defer\r\n");
        }
        printed = 1U;
        hal_sh_print("%-3u %-4u 0x%02X 0x%02X %-4d %-10u %-6u %u\r\n",
                     (unsigned)gid, (unsigned)st.turn, (unsigned)st.pick,
                     (unsigned)st.due_mask,
                     (st.last_ch == 0xFFU) ? -1 : (int)st.last_ch,
                     (unsigned)st.served_at_ms,
                     (unsigned)st.rounds, (unsigned)st.defer);
    }
    if (printed == 0U) {
        hal_sh_print("无 MUX 组（cfg_io 里没有 RS2260）\r\n");
    }
    return 0;
}

static int cmd_io(int argc, char *argv[])
{
    if ((argc >= 2) && (argv != NULL)) {
        if (strcmp(argv[1], "list") == 0) {
            return cmd_io_list();
        }
        if (strcmp(argv[1], "stat") == 0) {
            return cmd_io_stat();
        }
        if (strcmp(argv[1], "mux") == 0) {
            return cmd_io_mux();
        }
        if (strcmp(argv[1], "read") == 0) {
            return cmd_io_read((argc >= 3) ? argv[2] : NULL);
        }
        if (strcmp(argv[1], "out") == 0) {
            return cmd_io_out((argc >= 3) ? argv[2] : NULL);
        }
        if (strcmp(argv[1], "fault") == 0) {
            return cmd_io_fault((argc >= 3) ? argv[2] : NULL,
                                (argc >= 4) ? argv[3] : NULL);
        }
        if (strcmp(argv[1], "reauth") == 0) {
            return cmd_io_reauth((argc >= 3) ? argv[2] : NULL);
        }
    }
    hal_sh_print("io list | read <name> | out <name> | fault <name> <1|2> | "
                 "reauth <name> | stat | mux\r\n");
    return -1;
}

HAL_SH_EXPORT_CMD(io, cmd_io,
                  "io list | read <n> | out <n> | fault <n> <1|2> | reauth <n> | stat | mux");
