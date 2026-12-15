/**
 * @file    rte.c
 * @brief   RTE 核心：任务级输入快照 + (端口,写者) 意图槽 + 唯一提交器
 *
 * @details 合同见 `doc/bcm_frame/10-设计/T13-合同冻结稿.md`。本文件只做四件事：
 *          ① 任务开始把该任务消费的每个绑定**解包一次**并发布快照；
 *          ② 写接口把值记进 (端口, 写者) 槽（**不碰 Sig 影子**）；
 *          ③ 提交器从**所有仍有效候选**选胜者，整帧校验后一次写出；
 *          ④ 记录五段结果（意图/仲裁/载荷/请求/总线观察由 Com 统计提供）。
 *
 * @section RTE_ARB 为什么仲裁要看"所有有效候选"而不是"本轮 dirty"
 *          任务 A（10 ms）写保护值、任务 B（100 ms）写普通值。若只在本任务的
 *          dirty 意图里选，B 的提交会把 A 的保护值覆盖 —— 登记的优先级根本不起作用。
 *          因此每个写者有自己的槽和租期，**每次提交重新仲裁全部候选**。
 *
 * @section RTE_LEASE APP 与 OVERRIDE 的寿命不同
 *          - **APP 槽无租期**（`valid` 不带 `RTE_INTENT_LEASE` 位）：持续有效，
 *            直到下一次 APP 写入。这样 OVERRIDE 到期后才能"回落"到 APP 的最后值。
 *          - **OVERRIDE 槽必须带租期**：到期自动失效，`Rte_MainFunction` 发现后
 *            把该端口标脏并重新提交，帧就回到 APP 值。
 *          （V1.0 冻结稿原写"lease=0 仅本任务轮次有效"，实现时发现会导致
 *            OVERRIDE 到期后回落成"保持 OVERRIDE 值"——已按此修正并同步文档。）
 *
 * @warning 单上下文所有者：与 `Sig_*`/`Com_*` 必须同上下文；本文件无锁。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.2.0 | 2026-11-01 | binbina | A7 语义文档化：`Rte_TaskAbort` 是"作废全部意图"而非"回滚本轮"，
 * |        |            |         | 风险与"为什么不做真回滚"写进 `rte.h`；逻辑不变 |
 * | V1.1.0 | 2026-11-01 | binbina | 修租期判据（U2 评审 A1）：`lease_until == 0` 曾兼作"无租期"哨兵，
 * |        |            |         | `now + lease` 恰为 0 时 OVERRIDE 永不过期；改为 `valid` 的独立位
 * |        |            |         | `RTE_INTENT_LEASE`，零额外 RAM |
 * | V1.0.0 | 2026-10-29 | binbina | 首版：快照按任务、意图按 (端口,写者)、全候选仲裁、租期回落、五段结果 |
 *
 * @ingroup bsw_rte
 */

#include <string.h>

#include "rte.h"
#include "rte_cfg.h"
#include "rte_ext.h"
#include "com_port.h"   /* Com_Port_NowMs：与 Com 同一时基 */
#include "iohwab.h"    /* 本地后端：采样快照 / 输出提交 / 闭锁 */
#include "sig.h"

/* ================================================================
 * 静态状态（无动态分配）
 * ================================================================ */

/** @brief 任务级快照（按槽；槽 = 任务×绑定） */
static cfg_sig_frame_u  s_snap[CFG_RTE_SLOT_NUM];
static Rte_MetaType     s_snap_meta[CFG_RTE_SLOT_NUM];
/** @brief 该槽是否至少成功采集过一次（诊断读用；与"当前是否 OK"分开） */
static uint8_t          s_snap_valid[CFG_RTE_SLOT_NUM];
/**
 * @brief 本地（IOHWAB）端口的快照值
 *
 * @details 本地输入没有"帧"，不能用 `s_snap[]`（整帧 union）。用**同一 slot 编号空间**
 *          的标量数组，保证"任务内同版"与去重逻辑完全复用网络那套。
 * @note    只有 `backend=IOHWAB` 的槽会写这里；网络槽的值在 `s_snap[]`。
 */
static int32_t          s_local_val[CFG_RTE_SLOT_NUM];
/** @brief 本地输出的提交结果（与网络 `s_tx_res` 分开；令牌 bit31 区分） */
static Rte_CommitResultType s_local_res[CFG_RTE_PORT_NUM];
/** @brief 每个任务已激活次数（只表示"跑过几轮"，不是新数据判据） */
static uint16_t         s_cycle[CFG_RTE_TASK_NUM];
/** @brief 当前激活的任务（-1 = 无） */
static int16_t          s_active = -1;

/** @brief 已提交副本（TX 绑定；唯一基线） */
static cfg_sig_frame_u  s_tx_committed[CFG_RTE_TXB_NUM];
static uint8_t          s_tx_loaded[CFG_RTE_TXB_NUM];
static uint16_t         s_tx_seq[CFG_RTE_TXB_NUM];
static Rte_CommitResultType s_tx_res[CFG_RTE_TXB_NUM];
/** @brief 该绑定的"最新值还没发出去"标志（有界，只保留一个；不发队列） */
static uint8_t          s_tx_req_pending[CFG_RTE_TXB_NUM];

/** @brief 意图槽 `valid` 的 bit0：槽内有值 */
#define RTE_INTENT_VALID    0x01U
/** @brief 意图槽 `valid` 的 bit1：槽带租期
 *  @details 用独立位而不是 `lease_until == 0` 判"无租期"：`now + lease` 可能恰好
 *           等于 0（`now` 落在 2^32 - lease 附近，上电约 49.7 天时），旧写法会把
 *           该次 OVERRIDE 当成"永不过期"，保护值永久压住 APP 值且无任何计数。
 *           判据放在 `valid` 的位上，零额外 RAM，且与 `lease_until` 取值域无关。 */
#define RTE_INTENT_LEASE    0x02U

typedef struct {
    int32_t  value;        /**< 业务值（按端口 kind 解释） */
    uint32_t lease_until;  /**< 绝对到期时刻；仅当 valid 带 RTE_INTENT_LEASE 时有意义 */
    uint32_t ticket;       /**< 最近一次写入的令牌 */
    uint8_t  valid;        /**< RTE_INTENT_VALID / RTE_INTENT_LEASE 位组合 */
} rte_intent_t;
static rte_intent_t     s_intent[CFG_RTE_WRITER_NUM];
/** @brief 端口是否有未提交的变化 */
static uint8_t          s_port_dirty[CFG_RTE_PORT_NUM];

static Rte_PortStatType s_port_stat[CFG_RTE_PORT_NUM];

static uint8_t  s_inited;
static uint8_t  s_suspended;
static uint16_t s_generation;
static uint32_t s_ticket_seq;

/* ================================================================
 * 内部工具
 * ================================================================ */

static uint32_t now_ms(void)
{
    return Com_Port_NowMs();
}

static int32_t elapsed(uint32_t now, uint32_t since)
{
    /* 无符号差再转有符号：回绕安全（间隔 < 2^31） */
    return (int32_t)(now - since);
}

static uint8_t lease_expired(const rte_intent_t *it, uint32_t now)
{
    if ((it->valid & RTE_INTENT_LEASE) == 0U) {
        return 0U;      /* APP：无租期 */
    }
    return (elapsed(now, it->lease_until) >= 0) ? 1U : 0U;
}

/**
 * @brief 在某个端口的所有写者槽里选胜者（优先级高者胜；同级不可能，生成期已拒）
 * @return 1 = 有有效候选（*out 写入值）；0 = 无候选（调用方保留已提交值）
 */
static uint8_t arbitrate(uint16_t port, int32_t *out)
{
    const cfg_rte_port_t *p;
    const cfg_rte_writer_t *w;
    uint32_t now = now_ms();
    int best = -1;
    uint8_t best_role = 0U;
    uint8_t i;

    p = &cfg_rte_ports(NULL)[port];
    for (i = 0U; i < p->writer_num; i++) {
        uint16_t idx = (uint16_t)(p->first_writer + i);
        const rte_intent_t *it = &s_intent[idx];

        if (it->valid == 0U) {
            continue;
        }
        if (lease_expired(it, now) != 0U) {
            continue;           /* 过期候选不参与（清理交给 MainFunction） */
        }
        w = &cfg_rte_writers(NULL)[idx];
        if ((best < 0) || (w->role > best_role)) {
            best = (int)idx;
            best_role = w->role;
        }
    }
    if (best < 0) {
        return 0U;
    }
    *out = s_intent[best].value;
    return 1U;
}

/** @brief 已提交副本里该端口的当前业务值（用于"值没变就不提交"） */
static uint8_t committed_value(uint16_t b, uint16_t port, int32_t *out)
{
    return (rte_ext_fetch(port, &s_tx_committed[b], out) == RTE_OK) ? 1U : 0U;
}

/**
 * @brief 提交一个 TX 绑定
 * @note  整帧原子：任一端口 apply 失败 → 整帧不提交、副本不动（合同 3.10）。
 */
static void commit_binding(uint16_t b)
{
    const cfg_rte_txb_t *tb = &cfg_rte_txb(NULL)[b];
    cfg_sig_frame_u work;
    Rte_CommitResultType res;
    uint16_t i;
    uint8_t changed = 0U;

    (void)memset(&res, 0, sizeof(res));
    res.failed_port = 0xFFFFU;
    res.request_rc = 0x7FFFFFFF;
    res.payload_seq = s_tx_seq[b];

    if (s_tx_loaded[b] == 0U) {
        res.state = RTE_COMMIT_WRITE_REJECT;
        res.write_rc = (int32_t)HAL_ERR_NOT_INIT;
        s_tx_res[b] = res;
        return;
    }
    (void)memcpy(&work, &s_tx_committed[b], sizeof(work));

    for (i = 0U; i < tb->port_num; i++) {
        uint16_t port = (uint16_t)(tb->first_port + i);
        int32_t v;
        int32_t cur;

        if (s_port_dirty[port] == 0U) {
            continue;
        }
        if (arbitrate(port, &v) == 0U) {
            continue;               /* 无候选：保持已提交值 */
        }
        if ((committed_value(b, port, &cur) != 0U) && (cur == v)) {
            s_port_dirty[port] = 0U;
            continue;               /* 值没变：不算变化 */
        }
        if (rte_ext_apply(port, &work, v) != RTE_OK) {
            res.state = RTE_COMMIT_FRAME_REJECT;
            res.failed_port = port;
            s_port_stat[port].commit_fail++;
            s_tx_res[b] = res;
            return;                 /* 整帧不提交 */
        }
        changed = 1U;
    }

    if (changed == 0U) {
        res.state = RTE_COMMIT_NO_INTENT;
        res.payload_seq = s_tx_seq[b];
        s_tx_res[b] = res;
        return;
    }

    {
        hal_status_t rc = Sig_TxWrite((uint8_t)tb->binding, &work);

        if (rc != HAL_OK) {
            res.state = RTE_COMMIT_WRITE_REJECT;
            res.write_rc = (int32_t)rc;
            s_tx_res[b] = res;
            for (i = 0U; i < tb->port_num; i++) {
                s_port_stat[tb->first_port + i].commit_fail++;
            }
            return;
        }
    }

    (void)memcpy(&s_tx_committed[b], &work, sizeof(work));
    s_tx_seq[b]++;
    res.state = RTE_COMMIT_OK;
    res.write_rc = (int32_t)HAL_OK;
    res.payload_seq = s_tx_seq[b];

    if (tb->on_commit != 0U) {
        hal_status_t rc = Sig_TxRequest((uint8_t)tb->binding);

        res.request_rc = (int32_t)rc;
        if (rc != HAL_OK) {
            /* 载荷已是新值：**不回滚**（Com/Sig 都更新了）。
             * 回滚只会造成"影子与载荷不一致"（T13 评审 P0-2）。
             * 同时置"待请求"：Com 对最小间隔内的触发是**丢弃**（com.c:196），
             * 不重试就会"载荷更新了、事件永远不发"。 */
            res.state = RTE_COMMIT_PAYLOAD_ONLY;
            s_tx_req_pending[b] = 1U;
            for (i = 0U; i < tb->port_num; i++) {
                s_port_stat[tb->first_port + i].request_reject++;
            }
        } else {
            s_tx_req_pending[b] = 0U;
        }
    }

    for (i = 0U; i < tb->port_num; i++) {
        s_port_dirty[tb->first_port + i] = 0U;
        s_port_stat[tb->first_port + i].commit_ok++;
    }
    s_tx_res[b] = res;
}

/** @brief 提交所有"有脏端口"的绑定（按绑定表顺序，确定性） */
/**
 * @brief T12 三态 → RTE 统一五态
 *
 * @note  `SIG_NEVER` 映射成 `RTE_Q_INIT`：两者对业务的意义相同 —— "还没拿到有效数据"。
 *        "值来自矩阵初值"这一细节由 `src_quality` 保留，业务**不得**依赖它做分支。
 * @note  默认分支返回 `ERROR` 而不是 `VALID`：未知质量必须按**最坏**处理，
 *        否则新增一个枚举值忘了映射，会静默变成"数据可用"。
 */
/* IOHWAB 的五态与 RTE 的统一五态**必须**同值，否则映射会静默错位 */
_Static_assert((int)IOHWAB_Q_INIT == (int)RTE_Q_INIT, "quality INIT mismatch");
_Static_assert((int)IOHWAB_Q_VALID == (int)RTE_Q_VALID, "quality VALID mismatch");
_Static_assert((int)IOHWAB_Q_STALE == (int)RTE_Q_STALE, "quality STALE mismatch");
_Static_assert((int)IOHWAB_Q_ERROR == (int)RTE_Q_ERROR, "quality ERROR mismatch");
_Static_assert((int)IOHWAB_Q_DISABLED == (int)RTE_Q_DISABLED, "quality DISABLED mismatch");

static Rte_QualityType map_sig_quality(uint8_t q)
{
    switch (q) {
    case (uint8_t)SIG_FRESH:
        return RTE_Q_VALID;
    case (uint8_t)SIG_STALE:
        return RTE_Q_STALE;
    case (uint8_t)SIG_NEVER:
        return RTE_Q_INIT;
    default:
        return RTE_Q_ERROR;
    }
}

static void commit_dirty(void)
{
    uint16_t n = 0U;
    const cfg_rte_txb_t *tb = cfg_rte_txb(&n);
    uint16_t b;

    for (b = 0U; b < n; b++) {
        uint16_t i;
        uint8_t dirty = 0U;

        for (i = 0U; i < tb[b].port_num; i++) {
            if (s_port_dirty[tb[b].first_port + i] != 0U) {
                dirty = 1U;
                break;
            }
        }
        if (dirty != 0U) {
            commit_binding(b);
        }
    }
}

/**
 * @brief 提交所有"脏"的本地输出端口（逐端口，**无整帧原子**）
 *
 * @details 与 @ref commit_binding 的区别：
 *          - 没有帧：直接把胜者值写进 `IoHwAb_Write`；
 *          - 不保证跨端口原子：一路失败不影响另一路（合同修订 §7 3.6）；
 *          - 闭锁（`HAL_ERR_NOT_READY`）记 `RTE_COMMIT_WRITE_REJECT` + `suppressed`，
 *            **不重试** —— 重试要等业务重新授权（合同 L7）。
 * @note    **不做**"值没变就跳过"的优化（与网络侧不同）。原因：闭锁期间输出被强制成
 *          安全值，而意图可能是 ON；若按"已提交副本相同"跳过，就会出现
 *          ① 业务看不到 `suppressed`（以为是自己的值生效了）；
 *          ② 重新授权后也不会恢复（因为永远被判为"值没变"）。
 *          本地写引脚是幂等的，多写一次的代价远小于这两条。
 *          真正的节流靠 `s_port_dirty`：只有写意图/租期到期/授权才置位。
 */
static void commit_local(void)
{
    uint16_t num = 0U;
    const cfg_rte_port_t *ports = cfg_rte_ports(&num);
    uint16_t port;

    if (s_suspended != 0U) {
        return;
    }
    for (port = 0U; port < num; port++) {
        const cfg_rte_port_t *p = &ports[port];
        Rte_CommitResultType *res = &s_local_res[port];
        int32_t v = 0;
        bool suppressed = false;
        hal_status_t rc;

        if ((p->backend != (uint8_t)RTE_BACKEND_IOHWAB) || (p->dir != (uint8_t)RTE_DIR_TX)) {
            continue;
        }
        if (s_port_dirty[port] == 0U) {
            continue;
        }
        if (arbitrate(port, &v) == 0U) {
            continue;                    /* 无候选：保持已提交值 */
        }
        rc = IoHwAb_Write(p->io_id, v, &suppressed);
        /* 成功时填哨兵：`failed_port` 表达"哪一路失败"，成功还填下标就是误导 */
        res->failed_port = (rc == HAL_OK) ? 0xFFFFU : port;
        res->request_rc = 0x7FFFFFFF;
        if (rc == HAL_OK) {
            res->state = RTE_COMMIT_OK;
            res->write_rc = (int32_t)HAL_OK;
            res->payload_seq = (uint16_t)(res->payload_seq + 1U);
            s_port_stat[port].commit_ok++;
        } else if (rc == HAL_ERR_NOT_READY) {
            /* 保护闭锁：ON 被抑制。载荷**不回滚**（本来就没写），也不重试。 */
            res->state = RTE_COMMIT_WRITE_REJECT;
            res->write_rc = (int32_t)RTE_E_LOCKED;
            s_port_stat[port].request_reject++;
        } else {
            res->state = RTE_COMMIT_WRITE_REJECT;
            res->write_rc = (int32_t)rc;
            s_port_stat[port].commit_fail++;
        }
        s_port_dirty[port] = 0U;         /* 已处理（成功/抑制/失败都不本轮重试） */
    }
}

/* ================================================================
 * 生命周期
 * ================================================================ */

Rte_StatusType Rte_Init(void)
{
    uint16_t n = 0U;
    const cfg_rte_txb_t *tb;
    uint16_t i;

    if (s_inited != 0U) {
        return RTE_E_STATE;         /* 合同 L2：不做"受控重启" */
    }
    (void)memset(s_snap, 0, sizeof(s_snap));
    (void)memset(s_snap_meta, 0, sizeof(s_snap_meta));
    (void)memset(s_snap_valid, 0, sizeof(s_snap_valid));
    (void)memset(s_cycle, 0, sizeof(s_cycle));
    (void)memset(s_intent, 0, sizeof(s_intent));
    (void)memset(s_port_dirty, 0, sizeof(s_port_dirty));
    (void)memset(s_port_stat, 0, sizeof(s_port_stat));
    (void)memset(s_tx_seq, 0, sizeof(s_tx_seq));
    (void)memset(s_tx_loaded, 0, sizeof(s_tx_loaded));
    (void)memset(s_tx_req_pending, 0, sizeof(s_tx_req_pending));
    (void)memset(s_local_val, 0, sizeof(s_local_val));
    (void)memset(s_local_res, 0, sizeof(s_local_res));
    {
        /* ★ 枚举零值是 `RTE_COMMIT_OK`：不显式置 `NO_INTENT`，第一次写之后、
         *   真正提交之前查令牌会读到"成功"（评审 P1-4 的第三条）。 */
        uint16_t lp;
        for (lp = 0U; lp < (uint16_t)CFG_RTE_PORT_NUM; lp++) {
            s_local_res[lp].state = RTE_COMMIT_NO_INTENT;
            s_local_res[lp].failed_port = 0xFFFFU;
        }
    }
    s_active = -1;
    s_suspended = 0U;
    s_generation = 0U;
    s_ticket_seq = 0U;

    /* 已提交副本的起点 = Sig 当前影子（此时必须在"无写入窗口"内）。
     * 失败就整体失败：带着未装载的副本跑，第一次提交会把整帧写成 0。 */
    tb = cfg_rte_txb(&n);
    for (i = 0U; i < n; i++) {
        if (Sig_TxStaged((uint8_t)tb[i].binding, &s_tx_committed[i]) != HAL_OK) {
            return RTE_E_NOT_INIT;
        }
        s_tx_loaded[i] = 1U;
        s_tx_res[i].state = RTE_COMMIT_NO_INTENT;
        s_tx_res[i].failed_port = 0xFFFFU;
        s_tx_res[i].request_rc = 0x7FFFFFFF;
    }

    /* ★ 本地后端就绪门槛：装配表顺序对（Com → Sig → IoHwAb → Rte）不代表
     *   `IoHwAb_Init` 真的成功过。少了这道检查，IoHwAb 没起来时 Rte_Init 照样
     *   成功、业务被放行，本地端口一路静默失败（评审 P1-5）。 */
    {
        uint16_t pn = 0U;
        const cfg_rte_port_t *ports = cfg_rte_ports(&pn);
        uint16_t k;
        for (k = 0U; k < pn; k++) {
            if (ports[k].backend == (uint8_t)RTE_BACKEND_IOHWAB) {
                if (IoHwAb_IsReady() == 0U) {
                    return RTE_E_NOT_INIT;
                }
                break;
            }
        }
    }

    s_inited = 1U;
    return RTE_OK;
}

Rte_StatusType Rte_Suspend(void)
{
    uint16_t i;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    s_suspended = 1U;
    /* 清未提交意图：停机后再提交旧意图是"陈旧命令"（与 hal_can 的 start_gen 同一理由） */
    for (i = 0U; i < (uint16_t)CFG_RTE_WRITER_NUM; i++) {
        s_intent[i].valid = 0U;
    }
    (void)memset(s_port_dirty, 0, sizeof(s_port_dirty));
    (void)memset(s_snap_valid, 0, sizeof(s_snap_valid));
    (void)memset(s_tx_req_pending, 0, sizeof(s_tx_req_pending));
    /* 注意：不动 Com 的待发载荷 —— 那是 Com/CanSM 的职责（合同 L3） */
    return RTE_OK;
}

Rte_StatusType Rte_Resume(void)
{
    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    s_suspended = 0U;
    s_generation++;             /* 旧快照整体作废 */
    return RTE_OK;
}

uint16_t Rte_Generation(void)
{
    return s_generation;
}

/* ================================================================
 * 任务边界
 * ================================================================ */

Rte_StatusType Rte_TaskBegin(Rte_TaskIdType task)
{
    const cfg_rte_task_t *t;
    uint16_t i;
    uint8_t all_ok = 1U;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if (s_suspended != 0U) {
        return RTE_E_STATE;
    }
    if (task >= (Rte_TaskIdType)CFG_RTE_TASK_NUM) {
        return RTE_E_PARAM;
    }
    if (s_active >= 0) {
        return RTE_E_CONTEXT;   /* 重入拒绝（合同 2.7） */
    }

    t = &cfg_rte_tasks(NULL)[task];
    for (i = 0U; i < t->slot_num; i++) {
        uint16_t slot = (uint16_t)(t->first_slot + i);
        const cfg_rte_slot_t *s = &cfg_rte_slots(NULL)[slot];
        sig_info_t info;
        hal_status_t rc;

        /* ── 本地端口：读 IoHwAb 快照（不解包、不碰帧）── */
        if (s->backend == (uint8_t)RTE_BACKEND_IOHWAB) {
            iohwab_sample_t sm;

            if (IoHwAb_Read(s->io_id, &sm) != HAL_OK) {
                /* ★ 合同 L8：本地采集失败**不**计入 all_ok。
                 *   否则 runnable 会整体不执行 —— 而"处理故障的代码"正是 runnable 本身，
                 *   结果是"因为故障，所以没人处理故障"（T29a 评审 P1-C）。 */
                s_snap_meta[slot].status = RTE_E_ACQUIRE;
                s_snap_meta[slot].quality = RTE_Q_ERROR;
                s_snap_meta[slot].src_quality = (uint8_t)IOHWAB_Q_ERROR;
                s_snap_meta[slot].backend = (uint8_t)RTE_BACKEND_IOHWAB;
                s_snap_meta[slot].cycle = s_cycle[task];
                continue;
            }
            s_local_val[slot] = sm.value;
            s_snap_valid[slot] = 1U;
            s_snap_meta[slot].status = RTE_OK;
            s_snap_meta[slot].src_quality = sm.quality;
            s_snap_meta[slot].quality = (Rte_QualityType)sm.quality;   /* 同值，已 _Static_assert */
            s_snap_meta[slot].backend = (uint8_t)RTE_BACKEND_IOHWAB;
            s_snap_meta[slot].rx_at_ms = sm.sampled_at_ms;             /* 本地=最后成功采样 */
            s_snap_meta[slot].seq = sm.seq;
            s_snap_meta[slot].cycle = s_cycle[task];
            continue;
        }

        (void)memset(&info, 0, sizeof(info));
        rc = Sig_RxRead((uint8_t)s->binding, &s_snap[slot], &info);
        if (rc != HAL_OK) {
            /* 采集失败：保留上一版**值**，但状态必须显式，不能伪造 FRESH */
            s_snap_meta[slot].status = RTE_E_ACQUIRE;
            all_ok = 0U;
            continue;
        }
        s_snap_valid[slot] = 1U;
        s_snap_meta[slot].status = RTE_OK;
        s_snap_meta[slot].src_quality = (uint8_t)info.quality;
        s_snap_meta[slot].quality = map_sig_quality((uint8_t)info.quality);
        s_snap_meta[slot].backend = (uint8_t)RTE_BACKEND_SIG;
        s_snap_meta[slot].rx_at_ms = info.rx_at_ms;
        s_snap_meta[slot].seq = info.seq;
        s_snap_meta[slot].cycle = s_cycle[task];
    }

    if (s_cycle[task] < 0xFFFFU) {
        s_cycle[task]++;
    }
    /* 即使采集失败也要进入激活态：生成的包装总是配对调用 TaskEnd，
     * 否则一次失败就会把 active 卡死（实现时踩过）。 */
    s_active = (int16_t)task;
    return (all_ok != 0U) ? RTE_OK : RTE_E_ACQUIRE;
}

Rte_StatusType Rte_TaskEnd(Rte_TaskIdType task)
{
    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if ((s_active < 0) || (s_active != (int16_t)task)) {
        return RTE_E_CONTEXT;   /* 未 Begin 或任务不匹配 */
    }
    commit_dirty();     /* 网络：整帧原子 */
    commit_local();     /* 本地：逐端口 */
    s_active = -1;
    return RTE_OK;
}

Rte_StatusType Rte_TaskAbort(Rte_TaskIdType task)
{
    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if ((s_active < 0) || (s_active != (int16_t)task)) {
        return RTE_E_CONTEXT;
    }
    /* 放弃本轮：意图全部作废（快照同时失效，下一次 Begin 重建）。
     * ★ 注意这**不是**回滚：槽里存的是"写者最后一次写的值"，不含轮次信息，
     *   所以只能整体作废——已提交过轮次的 OVERRIDE 也会一起被清。
     *   语义与"为什么不做真回滚"写在 `rte.h` 的 `Rte_TaskAbort` 文档块里。 */
    {
        uint16_t i;
        for (i = 0U; i < (uint16_t)CFG_RTE_WRITER_NUM; i++) {
            s_intent[i].valid = 0U;
        }
        (void)memset(s_port_dirty, 0, sizeof(s_port_dirty));
    }
    s_active = -1;
    return RTE_OK;
}

/* ================================================================
 * 端口访问与写意图
 * ================================================================ */

Rte_StatusType Rte_SnapshotOf(Rte_PortIdType port, const cfg_sig_frame_u **frame,
                              Rte_MetaType *meta)
{
    const cfg_rte_port_t *p;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if ((frame == (const cfg_sig_frame_u **)0) || (port >= (Rte_PortIdType)CFG_RTE_PORT_NUM)) {
        return RTE_E_PARAM;
    }
    p = &cfg_rte_ports(NULL)[port];
    if (p->dir != (uint8_t)RTE_DIR_RX) {
        return RTE_E_PARAM;
    }
    if (s_active < 0) {
        return RTE_E_NOT_ACTIVE;    /* End/Abort 之后读端口（合同 2.7） */
    }
    if (p->task != (uint16_t)s_active) {
        return RTE_E_NOT_ACTIVE;    /* 端口不属于当前激活任务：禁止读别人的副本 */
    }
    if (p->slot >= (uint16_t)CFG_RTE_SLOT_NUM) {
        return RTE_E_PARAM;
    }
    if (meta != (Rte_MetaType *)0) {
        *meta = s_snap_meta[p->slot];
    }
    if (s_snap_meta[p->slot].status != RTE_OK) {
        return RTE_E_ACQUIRE;
    }
    *frame = &s_snap[p->slot];
    return RTE_OK;
}

/**
 * @brief 读一个本地（IOHWAB）端口的任务快照
 *
 * @note   ★ 本地端口采集失败**仍然返回 RTE_OK**：值给最后一次样本、`quality=ERROR`、
 *         `meta.status=E_ACQUIRE`。理由：业务必须能"读到坏消息"并据此进保护，
 *         而不是读不到（网络侧的 `E_ACQUIRE` 是"整帧取不到"，含义不同）。
 * @note   任务边界与网络端口完全一致：未 Begin / 端口不属于当前任务 → `E_NOT_ACTIVE`。
 */
Rte_StatusType Rte_LocalRead(Rte_PortIdType port, int32_t *value, Rte_MetaType *meta)
{
    const cfg_rte_port_t *p;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if (port >= (Rte_PortIdType)CFG_RTE_PORT_NUM) {
        return RTE_E_PARAM;
    }
    p = &cfg_rte_ports(NULL)[port];
    if ((p->backend != (uint8_t)RTE_BACKEND_IOHWAB) || (p->dir != (uint8_t)RTE_DIR_RX)) {
        return RTE_E_PARAM;
    }
    if (s_active < 0) {
        return RTE_E_NOT_ACTIVE;
    }
    if (p->task != (uint16_t)s_active) {
        return RTE_E_NOT_ACTIVE;
    }
    if (value != (int32_t *)0) {
        *value = s_local_val[p->slot];
    }
    if (meta != (Rte_MetaType *)0) {
        *meta = s_snap_meta[p->slot];
    }
    return RTE_OK;
}

Rte_StatusType Rte_WritePort(Rte_PortIdType port, int32_t value, uint8_t role,
                             uint32_t lease_ms, Rte_TicketType *ticket)
{
    const cfg_rte_port_t *p;
    const cfg_rte_writer_t *w;
    uint16_t n = 0U;
    uint16_t i;
    int slot = -1;
    Rte_StatusType st;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if (port >= (Rte_PortIdType)CFG_RTE_PORT_NUM) {
        return RTE_E_PARAM;
    }
    if (s_suspended != 0U) {
        return RTE_E_STATE;         /* 挂起中拒绝新意图 */
    }
    p = &cfg_rte_ports(NULL)[port];
    if (p->dir != (uint8_t)RTE_DIR_TX) {
        return RTE_E_PARAM;
    }
    w = cfg_rte_writers(&n);
    for (i = 0U; i < p->writer_num; i++) {
        uint16_t idx = (uint16_t)(p->first_writer + i);
        if (w[idx].role == role) {
            slot = (int)idx;
            break;
        }
    }
    if (slot < 0) {
        return RTE_E_PARAM;         /* 该角色没登记在这个端口上 */
    }
    if (role == (uint8_t)RTE_WRITER_OVERRIDE) {
        if ((lease_ms == 0U) || (lease_ms > 600000U)) {
            s_port_stat[port].bad_lease++;
            return RTE_E_PARAM;
        }
    } else if (lease_ms != 0U) {
        s_port_stat[port].bad_lease++;
        return RTE_E_PARAM;         /* APP 不接受租期 */
    }

    st = rte_ext_check(port, value);
    if (st != RTE_OK) {
        s_port_stat[port].rejected++;
        return st;                  /* L1：不进候选 */
    }

    s_intent[slot].value = value;
    s_intent[slot].valid = (role == (uint8_t)RTE_WRITER_OVERRIDE)
                           ? (uint8_t)(RTE_INTENT_VALID | RTE_INTENT_LEASE)
                           : (uint8_t)RTE_INTENT_VALID;
    s_intent[slot].lease_until = (role == (uint8_t)RTE_WRITER_OVERRIDE)
                                 ? (now_ms() + lease_ms) : 0U;
    s_ticket_seq++;
    if (s_ticket_seq == 0U) {
        s_ticket_seq = 1U;
    }
    if (p->backend == (uint8_t)RTE_BACKEND_IOHWAB) {
        /* 本地输出：令牌 bit31=1，低 16 位是**端口下标**（结果按端口存在 s_local_res） */
        s_intent[slot].ticket = RTE_TICKET_LOCAL_BIT | (uint32_t)port;
    } else {
        /* ★ 令牌编码的是 **txb 下标**（提交结果按它索引），不是 binding 下标；
         *   两者是不同的编号空间（一个绑定一个 txb，但下标不一定相等）。 */
        uint16_t txn = 0U;
        const cfg_rte_txb_t *tb = cfg_rte_txb(&txn);
        uint16_t t = 0U;
        for (i = 0U; i < txn; i++) {
            if (tb[i].binding == p->binding) {
                t = i;
                break;
            }
        }
        s_intent[slot].ticket = ((uint32_t)t << 16) | (s_ticket_seq & 0xFFFFU);
    }
    if (ticket != (Rte_TicketType *)0) {
        *ticket = s_intent[slot].ticket;
    }
    s_port_dirty[port] = 1U;
    return RTE_OK;
}

Rte_StatusType Rte_Commit(void)
{
    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if (s_active >= 0) {
        return RTE_E_CONTEXT;       /* 合同 3.13：活动期内禁止手工提交 */
    }
    /* ★ 两个后端都要提交：只做 `commit_dirty()` 会让本地意图一直挂着，
     *   却返回 OK —— 命令面看着成功、灯不动（评审 P1-4）。 */
    commit_dirty();
    commit_local();
    return RTE_OK;
}

void Rte_MainFunction(void)
{
    uint32_t now;
    uint16_t i;
    uint8_t expired_any = 0U;

    if ((s_inited == 0U) || (s_suspended != 0U)) {
        return;
    }
    now = now_ms();
    for (i = 0U; i < (uint16_t)CFG_RTE_WRITER_NUM; i++) {
        if ((s_intent[i].valid != 0U) && (lease_expired(&s_intent[i], now) != 0U)) {
            s_intent[i].valid = 0U;
            s_port_dirty[cfg_rte_writers(NULL)[i].port] = 1U;
            expired_any = 1U;
        }
    }
    if ((expired_any != 0U) && (s_active < 0)) {
        /* 只在没有激活时提交：激活期间的提交由 TaskEnd 负责，
         * 否则会在 runnable 执行到一半时改帧。 */
        commit_dirty();
        commit_local();
    }

    /* ── 最新值补发（有界：每绑定一个标志，不排队）──
     * Com 在最小间隔内会**丢弃**触发（`com.c:196`），只保证"合并"当已有 pending 时。
     * 这里每轮最多重试一次，直到发出或又有更新的值把标志刷新。 */
    {
        uint16_t n = 0U;
        const cfg_rte_txb_t *tb = cfg_rte_txb(&n);
        for (i = 0U; i < n; i++) {
            if ((s_tx_req_pending[i] != 0U) && (tb[i].on_commit != 0U)) {
                if (Sig_TxRequest((uint8_t)tb[i].binding) == HAL_OK) {
                    s_tx_req_pending[i] = 0U;
                    s_tx_res[i].state = RTE_COMMIT_OK;
                    s_tx_res[i].request_rc = (int32_t)HAL_OK;
                }
            }
        }
    }
}

/* ================================================================
 * 查询
 * ================================================================ */

Rte_StatusType Rte_DiagRead(Rte_PortIdType port, int32_t *value, Rte_MetaType *meta)
{
    const cfg_rte_port_t *p;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if ((value == (int32_t *)0) || (port >= (Rte_PortIdType)CFG_RTE_PORT_NUM)) {
        return RTE_E_PARAM;
    }
    p = &cfg_rte_ports(NULL)[port];
    if ((p->dir != (uint8_t)RTE_DIR_RX) || (p->slot >= (uint16_t)CFG_RTE_SLOT_NUM)) {
        return RTE_E_PARAM;
    }
    if (s_snap_valid[p->slot] == 0U) {
        return RTE_E_NOT_ACTIVE;    /* 任务从没跑过：没有"最近快照"可读 */
    }
    if (meta != (Rte_MetaType *)0) {
        *meta = s_snap_meta[p->slot];
    }
    if (p->backend == (uint8_t)RTE_BACKEND_IOHWAB) {
        /* ★ 本地端口没有帧：`rte_ext_fetch` 的分发表里没有它们的 case，
         *   直接调用会返回 E_PARAM，命令面再把它解释成"任务没跑过"（评审 P1-4）。
         *   本地的"最近值"就在标量槽里，直接取。 */
        *value = s_local_val[p->slot];
        return RTE_OK;
    }
    return rte_ext_fetch(port, &s_snap[p->slot], value);
}

Rte_StatusType Rte_GetWriteResult(Rte_TicketType ticket, Rte_CommitResultType *out)
{
    uint16_t b;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if (out == (Rte_CommitResultType *)0) {
        return RTE_E_PARAM;
    }
    if ((ticket & RTE_TICKET_LOCAL_BIT) != 0U) {
        /* 本地输出：低 16 位是端口下标 */
        b = (uint16_t)RTE_TICKET_INDEX(ticket);
        if (b >= (uint16_t)CFG_RTE_PORT_NUM) {
            return RTE_E_PARAM;
        }
        if (cfg_rte_ports(NULL)[b].backend != (uint8_t)RTE_BACKEND_IOHWAB) {
            return RTE_E_PARAM;          /* 令牌与端口类型不符：拒绝而不是猜 */
        }
        *out = s_local_res[b];
        return RTE_OK;
    }
    b = (uint16_t)(ticket >> 16);
    if (b >= (uint16_t)CFG_RTE_TXB_NUM) {
        return RTE_E_PARAM;
    }
    *out = s_tx_res[b];
    return RTE_OK;
}

/* 输出状态值必须与 IOHWAB 的枚举一致（Rte_OutputStatusType::state 直接透传） */
_Static_assert((int)IOHWAB_OUT_UNKNOWN == 0, "output state UNKNOWN mismatch");
_Static_assert((int)IOHWAB_OUT_REQUESTED == 1, "output state REQUESTED mismatch");
_Static_assert((int)IOHWAB_OUT_APPLIED == 2, "output state APPLIED mismatch");
_Static_assert((int)IOHWAB_OUT_LOCKED == 3, "output state LOCKED mismatch");

Rte_StatusType Rte_GetOutputStatus(Rte_PortIdType port, Rte_OutputStatusType *out)
{
    const cfg_rte_port_t *p;
    iohwab_out_status_t st;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if ((out == (Rte_OutputStatusType *)0) || (port >= (Rte_PortIdType)CFG_RTE_PORT_NUM)) {
        return RTE_E_PARAM;
    }
    p = &cfg_rte_ports(NULL)[port];
    if ((p->backend != (uint8_t)RTE_BACKEND_IOHWAB) || (p->dir != (uint8_t)RTE_DIR_TX)) {
        return RTE_E_NOT_SUPPORTED;      /* 网络端口没有"负载诊断"概念 */
    }
    if (IoHwAb_GetOutputStatus(p->io_id, &st) != HAL_OK) {
        return RTE_E_PARAM;
    }
    out->state = st.state;
    out->diag = st.diag;
    out->suppressed = st.suppressed;
    out->reserved = 0U;
    out->fault_generation = st.fault_generation;
    out->reserved2 = 0U;
    out->request_seq = st.request_seq;
    out->applied_seq = st.applied_seq;
    out->forced_at_ms = st.forced_at_ms;
    out->applied_value = st.applied_value;
    out->last_error = st.last_error;
    return RTE_OK;
}

Rte_StatusType Rte_ReauthorizeOutput(Rte_PortIdType port)
{
    const cfg_rte_port_t *p;

    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if (port >= (Rte_PortIdType)CFG_RTE_PORT_NUM) {
        return RTE_E_PARAM;
    }
    p = &cfg_rte_ports(NULL)[port];
    if ((p->backend != (uint8_t)RTE_BACKEND_IOHWAB) || (p->dir != (uint8_t)RTE_DIR_TX)) {
        return RTE_E_NOT_SUPPORTED;
    }
    if (IoHwAb_ReauthorizeOutput(p->io_id) != HAL_OK) {
        return RTE_E_LOCKED;             /* 当前无闭锁：不需要授权 */
    }
    /* 授权后把端口标脏，让下一轮提交把当前意图重新写下去 */
    s_port_dirty[port] = 1U;
    return RTE_OK;
}

Rte_StatusType Rte_GetPortStat(Rte_PortIdType port, Rte_PortStatType *out)
{
    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if ((out == (Rte_PortStatType *)0) || (port >= (Rte_PortIdType)CFG_RTE_PORT_NUM)) {
        return RTE_E_PARAM;
    }
    *out = s_port_stat[port];
    return RTE_OK;
}

Rte_StatusType Rte_GetBindingResult(uint16_t txb, Rte_CommitResultType *out)
{
    if (s_inited == 0U) {
        return RTE_E_NOT_INIT;
    }
    if ((out == (Rte_CommitResultType *)0) || (txb >= (uint16_t)CFG_RTE_TXB_NUM)) {
        return RTE_E_PARAM;
    }
    *out = s_tx_res[txb];
    return RTE_OK;
}
