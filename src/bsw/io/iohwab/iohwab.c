/**
 * @file    iohwab.c
 * @brief   本地 I/O 硬件抽象实现（三表驱动 + 保护闭锁）
 *
 * @details 实现说明见 `iohwab.h` 的模块文档。这里只记**实现上的关键决定**：
 *
 *          1. **去抖在逻辑域做**：先按 `active_high` 换算成"有效/无效"，再去抖。
 *             物理域去抖会让高低有效的两路信号共用同一套比较逻辑，容易搞反。
 *          2. **读失败要重建稳定区间**：`board_selftest` 的实现是"读失败直接 return"，
 *             恢复后可能拿一个旧的 `raw_since_ms` 判定"已稳定" → 需重建（评审 §11 指出）。
 *          3. **质量每轮更新、采样按周期**：`STALE` 必须及时出现，不能等下一次采样。
 *          4. **错误不降级**：`err != 0` 一直是 `ERROR`，不因时间变长变 `STALE`。
 *          5. **写闭锁只抑制 ON**：安全方向（OFF）永远放行，否则故障时连灭灯都做不到。
 *
 * @author  binbina
 * @version V1.3.0
 *
 * @ingroup bsw_io
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：DIRECT_* 采样/去抖/标定/五态质量 + 输出闭锁/代际/重新授权 + 故障注入 |
 * | V1.1.0 | 2026-10-30 | binbina | 接入 MUX/EXP：采样与输出全走接缝；输出去重加**器件代际**（扩展器 recover 后同值必须重写）；强制安全与上电安全改用接缝（扩展器 `pin==NULL` 也可执行）；采集错误码 16 位；初始化校验 EXP 位方向 |
 * | V1.2.0 | 2026-10-30 | binbina | T38 组扫描调度：每组每周期只选一个通道，在到期通道间轮转；作业未完成时粘住；新增 `IoHwAb_GetMuxStat` |
 * | V1.2.1 | 2026-11-01 | binbina | 修 `on_fault` 的关断成功分支漏清 `out_err`（U2 评审 A8）：写失败后再关断成功，诊断仍报旧故障码且无复位手段 |
 * | V1.3.0 | 2026-11-02 | binbina | 接入 Det：采样故障与恢复各记一条，**只在状态跳变时上报**（10 ms 周期逐次上报会在两秒内刷满 32 条环） |
 */

#include "iohwab.h"

#include "iohwab_dev.h"
#include "det.h"             /* Det_ReportError —— 采样故障/恢复的跳变记录 */

#include <stddef.h>
#include <string.h>          /* memset */

#include "com_port.h"        /* Com_Port_NowMs —— 与 Com 同一时基 */
#include "hal_adc.h"
#include "hal_dio.h"
#include "periph/cfg_io.h"

/* 种类值必须与 RTE 的枚举对齐（两个头文件不能互相 include：cfg/bsw 与 rte 分属不同层） */
_Static_assert((uint8_t)CFG_IO_KIND_BOOL == 1U, "CFG_IO_KIND_BOOL must match rte_port_kind_t");
_Static_assert((uint8_t)CFG_IO_KIND_PHYS_MILLI == 4U, "CFG_IO_KIND_PHYS_MILLI must match rte_port_kind_t");

#define IOHWAB_IDX_NONE   (0xFFFFU)

/** @brief 一个信号位的运行时状态（RAM；不放进 cfg） */
typedef struct {
    /* ── 输入 ── */
    uint8_t  raw_active;      /**< 极性换算后的逻辑值（去抖输入） */
    uint8_t  stable_active;   /**< 去抖确认后的逻辑值 */
    uint8_t  has_published;   /**< 是否成功发布过（决定 INIT vs STALE） */
    uint16_t err;             /**< 当前错误码（0=无；非 0 时质量恒 ERROR；`-HAL_ERR_*` 正值） */
    uint8_t  cand_valid;      /**< 去抖候选是否有效（错误/长间隔后必须重建） */
    int32_t  value;           /**< 最近发布值 */
    uint32_t raw_since_ms;    /**< 当前 raw 电平从何时开始 */
    uint32_t last_sample_ms;  /**< 最后一次**成功**读取时刻（判采样是否中断） */
    uint32_t sampled_at_ms;   /**< 最后**成功**发布时刻 */
    uint32_t seq;             /**< 成功发布计数 */
    uint32_t next_due_ms;     /**< 下次采样到期 */
    uint32_t expect_ms;       /**< **预期服务间隔**（MUX 信号 > period；判"采样中断"用它） */
    /* ── 输出 ── */
    int32_t  req_value;       /**< 最近受理的请求值 */
    int32_t  applied_value;   /**< 最近已执行值 */
    uint32_t applied_gen;     /**< 最近一次成功执行时**器件代际**（去重必须比对它） */
    uint32_t request_seq;
    uint32_t applied_seq;
    uint8_t  out_state;       /**< @ref iohwab_out_state_t */
    uint8_t  diag;            /**< 当前诊断结论 */
    uint8_t  latched;         /**< 保护闭锁（跨任务/租期/Suspend 有效） */
    uint8_t  suppressed;      /**< 最近一次写是否被抑制 */
    uint16_t out_err;         /**< 最近一次输出动作的错误码（0=成功；正数，便于命令面显示） */
    uint16_t fault_gen;       /**< 故障事件计数（含 KEEP/重复注入） */
    uint32_t forced_at_ms;    /**< 强制安全动作时刻 */
} iohwab_rt_t;

static iohwab_rt_t     s_rt[CFG_IO_SIGNAL_NUM];
static iohwab_stats_t  s_stats;
static uint8_t         s_inited;

/* ══════════════════════════════════════════════════════════════
 * MUX 组扫描调度
 * ══════════════════════════════════════════════════════════════
 *
 * 问题：一个组同一时刻只能选通一个通道。若让每个信号各自去"抢"组，
 * 表里靠前的信号每轮都先抢到，靠后的永远等 —— 表现是**后面那路一路 STALE，
 * 而 `io stat` 的 `sample_err` 还是 0**，看起来像"传感器坏了"。
 * （这是代码推导 + 主机夹具可复现的结论：`test_iohwab_dev` S10 把 `turn` 恒置 0
 *   后，ch5 一路读不到。**不是**真实器件上的实测 —— 本板没有 RS2260。）
 *
 * 做法：**每组每周期只选一个通道**，在"本周期到期的通道"里轮转；
 * 一个通道的作业完成后指针才前进。这样每个到期通道的等待上界是
 * `通道数 × 一次作业耗时`，与它在表里的位置无关。
 *
 * 不放进接缝的原因：轮转需要知道"谁到期了"，而周期是 IoHwAb 的知识；
 * 接缝只该回答"这组的作业做到哪一步"。
 */

/** @brief MUX 组数软件上限（与 rs2260 的 RS2260_MAX_GROUPS 对齐） */
#define IOHWAB_MUX_GROUPS_MAX   (8U)
/** @brief 通道数上限（RS2260 为 8） */
#define IOHWAB_MUX_CH_MAX       (8U)
/** @brief "非 MUX 信号"的标记 */
#define IOHWAB_MUX_NONE         (0xFFU)

/** @brief 信号 → (组, 通道) 的静态映射（Init 时算一次） */
typedef struct {
    uint8_t gid;
    uint8_t ch;
} iohwab_muxref_t;

/** @brief 采样结果：**DONE 与 DEFER 必须分开**，否则"没轮到"会被当成"采过了" */
typedef enum {
    SMP_DONE = 0U,   /**< 硬件读已完成（值可能因去抖未发布） */
    SMP_DEFER,       /**< 本轮不是它的窗口（稳定中 / 没轮到）：不推进周期 */
    SMP_ERR          /**< 真错误（已按错误发布） */
} sample_res_t;

static iohwab_muxref_t s_muxref[CFG_IO_SIGNAL_NUM];
static uint8_t  s_mux_groups;                                   /**< 实际组数 */
static uint8_t  s_scan_due[IOHWAB_MUX_GROUPS_MAX];              /**< 本周期到期通道位图 */
static uint8_t  s_scan_pick[IOHWAB_MUX_GROUPS_MAX];             /**< 本周期选中的通道 */
static uint8_t  s_scan_turn[IOHWAB_MUX_GROUPS_MAX];             /**< 轮转指针 */
static uint8_t  s_scan_done[IOHWAB_MUX_GROUPS_MAX];             /**< 本轮作业已完成，下轮推进指针 */
static uint8_t  s_scan_last_ch[IOHWAB_MUX_GROUPS_MAX];
static uint32_t s_scan_served[IOHWAB_MUX_GROUPS_MAX];
static uint32_t s_scan_rounds[IOHWAB_MUX_GROUPS_MAX];
static uint32_t s_scan_defer[IOHWAB_MUX_GROUPS_MAX];
static uint8_t  s_grp_mask[IOHWAB_MUX_GROUPS_MAX];   /**< 组内实际使用的通道位图（算 K 用） */

/* ══════════════════════════════════════════════════════════════
 * 内部工具
 * ══════════════════════════════════════════════════════════════ */

/**
 * @brief 受检的 `raw * num / den`（int64 中间值，结果必须在 int32 内）
 * @return 0 成功；-1 溢出/非法
 * @note  ADC 满量程 4095 × 5000 = 2.0e7 远小于 int32，但这张表允许配置任意标定，
 *        所以按通用受检乘法写，不假设"数值一定小"。
 */
static int scale_i32(uint16_t raw, int32_t num, uint16_t den, int32_t *out)
{
    int64_t v;

    if ((den == 0U) || (out == NULL)) {
        return -1;
    }
    v = (int64_t)raw * (int64_t)num;
    if ((v > (int64_t)INT32_MAX * (int64_t)den) ||
        (v < (int64_t)INT32_MIN * (int64_t)den)) {
        return -1;
    }
    v /= (int64_t)den;
    *out = (int32_t)v;
    return 0;
}

/** @brief 逻辑值 → 物理电平（按 `active_high` 换算） */
static bool to_phys(const cfg_io_signal_t *c, int32_t logical)
{
    bool on = (logical != 0);

    return (c->active_high != 0U) ? on : (!on);
}

/** @brief 物理电平 → 逻辑值 */
static uint8_t to_logical(const cfg_io_signal_t *c, bool phys)
{
    uint8_t high = (phys ? 1U : 0U);

    return (high == c->active_high) ? 1U : 0U;
}

/** @brief 去重用的"无代际"哨兵：取不到就当作永不相等的旧证据 */
#define IOHWAB_GEN_UNKNOWN   (0xFFFFFFFFUL)

/**
 * @brief 取该输出的器件代际（取不到返回哨兵，从而**禁止**去重）
 * @note  为什么失败要返回哨兵而不是 0：DIRECT 路径的合法代际就是 0，
 *        返回 0 会让"取不到代际"与"直连引脚"混为一谈，去重又变成盲的。
 */
static uint32_t output_gen(uint16_t route)
{
    uint32_t gen = 0U;

    if (IohwabDev_OutputGen(route, &gen) != HAL_OK) {
        return IOHWAB_GEN_UNKNOWN;
    }
    return gen;
}

static hal_status_t check_cfg(uint16_t idx)
{
    const cfg_io_signal_t  *c = &cfg_io_signals(NULL)[idx];
    const cfg_io_route_t   *r;
    const cfg_io_resource_t *res;
    uint16_t num = 0U;

    (void)cfg_io_routes(&num);
    if (c->route >= num) {
        return HAL_ERR_PARAM;            /* 路径越界 */
    }
    r = &cfg_io_routes(NULL)[c->route];

    (void)cfg_io_resources(&num);
    if (r->resource >= num) {
        return HAL_ERR_PARAM;            /* 资源越界 */
    }
    res = &cfg_io_resources(NULL)[r->resource];

    /* 路径与方向必须自洽（T36/T37：DIRECT + MUX + EXP 三类） */
    if (c->dir == (uint8_t)CFG_IO_DIR_DI) {
        if ((r->path != (uint8_t)CFG_IO_PATH_DIRECT_DIN) &&
            (r->path != (uint8_t)CFG_IO_PATH_MUX_DIN) &&
            (r->path != (uint8_t)CFG_IO_PATH_EXP_DIN)) {
            return HAL_ERR_PARAM;
        }
    } else if (c->dir == (uint8_t)CFG_IO_DIR_DO) {
        if ((r->path != (uint8_t)CFG_IO_PATH_DIRECT_DOUT) &&
            (r->path != (uint8_t)CFG_IO_PATH_EXP_DOUT)) {
            return HAL_ERR_PARAM;
        }
    } else if (c->dir == (uint8_t)CFG_IO_DIR_AI) {
        if ((r->path != (uint8_t)CFG_IO_PATH_DIRECT_AIN) &&
            (r->path != (uint8_t)CFG_IO_PATH_MUX_AIN)) {
            return HAL_ERR_PARAM;
        }
    } else {
        return HAL_ERR_PARAM;
    }

    /* 能力：资源必须支持该方向 */
    if (c->dir == (uint8_t)CFG_IO_DIR_DI) {
        if ((res->capability & (uint8_t)CFG_IO_CAP_DI) == 0U) {
            return HAL_ERR_PARAM;
        }
    } else if (c->dir == (uint8_t)CFG_IO_DIR_DO) {
        if ((res->capability & (uint8_t)CFG_IO_CAP_DO) == 0U) {
            return HAL_ERR_PARAM;
        }
    } else if (c->dir == (uint8_t)CFG_IO_DIR_AI) {
        if ((res->capability & (uint8_t)CFG_IO_CAP_AI) == 0U) {
            return HAL_ERR_PARAM;
        }
    } else {
        return HAL_ERR_PARAM;
    }

    /* 诊断要求 ⊆ 硬件能力（**这是 EVK 上必须为 0 的原因**） */
    if ((c->diag_faults & (uint8_t)~(res->capability)) != 0U) {
        return HAL_ERR_PARAM;
    }

    /* 时序：输入必须有周期，且年龄要大于周期 */
    if ((c->dir == (uint8_t)CFG_IO_DIR_DI) || (c->dir == (uint8_t)CFG_IO_DIR_AI)) {
        if ((c->period_ms == 0U) || (c->max_age_ms <= c->period_ms)) {
            return HAL_ERR_PARAM;
        }
    }
    if (c->dir == (uint8_t)CFG_IO_DIR_AI) {
        if ((c->cal_scale_den == 0U) || (c->cal_scale_num <= 0)) {
            return HAL_ERR_PARAM;
        }
        if (res->type != (uint8_t)CFG_IO_RES_ADC) {
            return HAL_ERR_PARAM;
        }
    }
    if ((c->dir == (uint8_t)CFG_IO_DIR_DO) &&
        (res->type != (uint8_t)CFG_IO_RES_PIN) && (res->type != (uint8_t)CFG_IO_RES_EXP)) {
        return HAL_ERR_PARAM;
    }

    /* 扩展器端点：实例/位号必须存在，且**位方向必须与扩展器配置一致**。
     * ★ 这条不靠 cfgcheck 兜底：位落在 `out_mask` 之外时，`pca9555_write_outputs`
     *   会把掩码裁成 0 然后返回**成功** —— 上层标 APPLIED，而器件一点没动
     *   （N 轮 P0-6 的"零动作假成功"）。运行期也要拦一次。 */
    if (res->type == (uint8_t)CFG_IO_RES_EXP) {
        const cfg_io_expander_t *exp;
        uint16_t en = 0U;
        uint16_t bit;

        exp = cfg_io_expanders(&en);
        if ((exp == NULL) || (res->instance >= en)) {
            return HAL_ERR_PARAM;
        }
        if (res->phys_ch > 15U) {
            return HAL_ERR_PARAM;
        }
        bit = (uint16_t)(1U << res->phys_ch);
        if (c->dir == (uint8_t)CFG_IO_DIR_DO) {
            if ((exp[res->instance].out_mask & bit) == 0U) {
                return HAL_ERR_PARAM;    /* 输出位却配成输入方向 */
            }
        } else {
            if ((exp[res->instance].out_mask & bit) != 0U) {
                return HAL_ERR_PARAM;    /* 输入位却是输出方向：读到的是锁存值，不是引脚 */
            }
        }
    }
    return HAL_OK;
}

/* ══════════════════════════════════════════════════════════════
 * 初始化
 * ══════════════════════════════════════════════════════════════ */

hal_status_t IoHwAb_Init(void)
{
    uint16_t num = 0U;
    uint16_t i;
    uint16_t j;

    if (s_inited != 0U) {
        return HAL_ERR_ALREADY_INIT;
    }

    (void)cfg_io_signals(&num);
    if (num == 0U) {
        return HAL_ERR_PARAM;
    }

    (void)memset(s_rt, 0, sizeof(s_rt));
    (void)memset(&s_stats, 0, sizeof(s_stats));

    for (i = 0U; i < num; i++) {
        const cfg_io_signal_t *c = &cfg_io_signals(NULL)[i];
        hal_status_t rc = check_cfg(i);

        if (rc != HAL_OK) {
            return rc;
        }
        /* 稳定 ID 必须唯一（跨表引用靠它，重复会让诊断指向错信号） */
        for (j = 0U; j < i; j++) {
            if (cfg_io_signals(NULL)[j].id == c->id) {
                return HAL_ERR_PARAM;
            }
        }
        s_rt[i].value = c->initial_value;
        s_rt[i].req_value = c->initial_value;
        s_rt[i].applied_value = c->initial_value;
        s_rt[i].out_state = (uint8_t)IOHWAB_OUT_UNKNOWN;
        s_rt[i].next_due_ms = 0U;    /* 第一轮 MainFunction 立刻采 */
    }

    /* ── 扫描调度：把每个 MUX 信号解析成 (组, 通道)，并清调度状态 ──
     * 这一步放在 Init 而不是每周期做：它只依赖 cfg，运行期不该再解表。 */
    {
        uint16_t gn = 0U;
        uint16_t cn = 0U;
        const cfg_io_mux_chip_t *chips;
        uint8_t g;

        (void)cfg_io_mux_groups(&gn);
        chips = cfg_io_mux_chips(&cn);
        if (gn > (uint16_t)IOHWAB_MUX_GROUPS_MAX) {
            return HAL_ERR_PARAM;
        }
        s_mux_groups = (uint8_t)gn;
        for (g = 0U; g < IOHWAB_MUX_GROUPS_MAX; g++) {
            s_scan_due[g] = 0U;
            s_scan_pick[g] = IOHWAB_MUX_NONE;
            s_scan_turn[g] = 0U;
            s_scan_done[g] = 0U;
            s_scan_last_ch[g] = IOHWAB_MUX_NONE;
            s_scan_served[g] = 0U;
            s_scan_rounds[g] = 0U;
            s_scan_defer[g] = 0U;
            s_grp_mask[g] = 0U;
        }
        for (i = 0U; i < num; i++) {
            const cfg_io_route_t *r = &cfg_io_routes(NULL)[cfg_io_signals(NULL)[i].route];

            s_muxref[i].gid = IOHWAB_MUX_NONE;
            s_muxref[i].ch = 0U;
            if ((r->path != (uint8_t)CFG_IO_PATH_MUX_DIN) &&
                (r->path != (uint8_t)CFG_IO_PATH_MUX_AIN)) {
                continue;
            }
            if (r->device >= cn) {
                return HAL_ERR_PARAM;
            }
            if ((chips[r->device].group >= s_mux_groups) ||
                (r->channel >= (uint8_t)IOHWAB_MUX_CH_MAX)) {
                return HAL_ERR_PARAM;
            }
            s_muxref[i].gid = chips[r->device].group;
            s_muxref[i].ch = r->channel;
            s_grp_mask[s_muxref[i].gid] |= (uint8_t)(1U << s_muxref[i].ch);
        }
        /* 预期服务间隔：MUX 信号要等轮转，间隔 ≈ (2K+1)×period（与 R37 同一公式）。
         * 它只用于判"采样是否中断"，所以取 max_age 作上限（超过 max_age 本来就 STALE 了）。 */
        for (i = 0U; i < num; i++) {
            const cfg_io_signal_t *c = &cfg_io_signals(NULL)[i];
            uint32_t per = (uint32_t)c->period_ms;
            uint8_t g = s_muxref[i].gid;

            if ((c->period_ms == 0U) || (g >= s_mux_groups)) {
                s_rt[i].expect_ms = per;
                continue;
            }
            {
                uint8_t mask = s_grp_mask[g];
                uint32_t k = 0U;
                uint8_t b;

                for (b = 0U; b < (uint8_t)IOHWAB_MUX_CH_MAX; b++) {
                    if ((mask & (uint8_t)(1U << b)) != 0U) {
                        k++;
                    }
                }
                s_rt[i].expect_ms = (2U * k + 1U) * per;
            }
            if ((c->max_age_ms != 0U) && (s_rt[i].expect_ms > (uint32_t)c->max_age_ms)) {
                s_rt[i].expect_ms = (uint32_t)c->max_age_ms;
            }
        }
    }

    /* 接缝层：校验 cfg 与器件实例，初始化已编入的器件（零实例=零 HAL 调用） */
    {
        hal_status_t rc = IohwabDev_Init();
        if (rc != HAL_OK) {
            return rc;
        }
    }

    /* ★ 扩展器"开路诊断"能力复核：PCA9555 的 IO 有内部上拉，TCA9539 没有。
     *   资源上声明了 CAP_DIAG_OPEN 就等于声称"悬空能判开路" —— 在
     *   `TCA9539 + 无外部上拉` 的板子上这句话是假的，必须拒绝启动，
     *   而不是等现场把"线松了"读成"高电平=正常"（cfgcheck R36 是同一规则的静态版）。 */
    for (i = 0U; i < num; i++) {
        const cfg_io_signal_t   *c = &cfg_io_signals(NULL)[i];
        const cfg_io_route_t    *r;
        const cfg_io_resource_t *res;
        uint8_t can = 0U;

        if ((c->dir != (uint8_t)CFG_IO_DIR_DI) && (c->dir != (uint8_t)CFG_IO_DIR_DO)) {
            continue;
        }
        if (c->enabled == 0U) {
            continue;
        }
        r = &cfg_io_routes(NULL)[c->route];
        if ((r->path != (uint8_t)CFG_IO_PATH_EXP_DIN) &&
            (r->path != (uint8_t)CFG_IO_PATH_EXP_DOUT)) {
            continue;
        }
        res = &cfg_io_resources(NULL)[r->resource];
        if ((res->capability & (uint8_t)CFG_IO_CAP_DIAG_OPEN) == 0U) {
            continue;
        }
        /* 输出位一律不可做开路诊断：扩展器没有电流/电压反馈（与 cfgcheck R36 同一条）。
         * ★ 两处判据必须一致 —— 否则静态放过、运行期不查，等于只有一半的守门。 */
        if (c->dir == (uint8_t)CFG_IO_DIR_DO) {
            return HAL_ERR_PARAM;
        }
        if ((IohwabDev_ExpCanDetectOpen(res->instance, &can) != HAL_OK) || (can == 0U)) {
            return HAL_ERR_PARAM;
        }
    }

    /* ── 上电安全：先把所有输出写成 safe_value（在任何业务写之前）── */
    for (i = 0U; i < num; i++) {
        const cfg_io_signal_t *c = &cfg_io_signals(NULL)[i];
        const cfg_io_route_t  *r;
        const cfg_io_resource_t *res;

        if ((c->dir != (uint8_t)CFG_IO_DIR_DO) || (c->enabled == 0U)) {
            continue;
        }
        (void)res;
        (void)r;
        if (IohwabDev_WriteDout(c->route, to_phys(c, c->safe_value)) != HAL_OK) {
            return HAL_ERR_HARDWARE;    /* 上电安全写不进去：宁可起不来 */
        }
        s_rt[i].applied_value = c->safe_value;
        s_rt[i].applied_gen = output_gen(c->route);
        s_rt[i].out_state = (uint8_t)IOHWAB_OUT_APPLIED;
    }

    s_inited = 1U;
    return HAL_OK;
}

/* ══════════════════════════════════════════════════════════════
 * 采样
 * ══════════════════════════════════════════════════════════════ */

static void publish_ok(uint16_t idx, int32_t value, uint32_t now)
{
    iohwab_rt_t *rt = &s_rt[idx];

    /* ★ 只在**故障 → 正常**的跳变时留一条记录。
     *   采样是 10 ms 周期的，逐次上报会在两秒内把 Det 的 32 条环刷满，
     *   真正的第一个错误反而被挤掉了 —— 那正是最该留下的那条。 */
    if (rt->err != 0U) {
        Det_ReportError((uint16_t)DET_MOD_IOHWAB, (uint8_t)idx, 0U, DET_ERR_RECOVERED);
    }
    rt->value = value;
    rt->err = 0U;
    rt->sampled_at_ms = now;
    rt->seq++;
    rt->has_published = 1U;
    s_stats.sampled++;
}

static void publish_err(uint16_t idx, hal_status_t rc, uint32_t now)
{
    iohwab_rt_t *rt = &s_rt[idx];
    uint16_t was_err = rt->err;

    /* 错误码存正值便于命令面显示（HAL 是负值域）。
     * ★ 必须 16 位：模块段码到 -403，8 位会在 256 处截断，诊断看到的是错值。 */
    rt->err = (uint16_t)((rc < 0) ? -(int32_t)rc : (int32_t)rc);
    /* ★ 作废候选：失败期间的"盲区"不能算进稳定区间。
     *   否则"候选 ON → 10 ms 失败 → 40 ms 恢复"会让恢复后的**第一个**样本就通过
     *   20 ms 去抖（评审 P1-2 的原始反例）。重建必须从**恢复后的第一个成功样本**起算。 */
    rt->cand_valid = 0U;
    s_stats.sample_err++;

    /* ★ 只在**正常 → 故障**的跳变时记一条，理由同 publish_ok。
     *   `idx` 写进 instance_id：信号编号是唯一能把记录对回 cfg_io 表的线索。
     *   当前 cfg_io 最多十几条信号，8 位够用；将来若超过 255 条，这里要先扩字段。 */
    if (was_err == 0U) {
        Det_ReportError((uint16_t)DET_MOD_IOHWAB, (uint8_t)idx, 0U, rt->err);
    }
}

static sample_res_t sample_din(uint16_t idx, uint32_t now)
{
    const cfg_io_signal_t *c = &cfg_io_signals(NULL)[idx];
    iohwab_rt_t *rt = &s_rt[idx];
    uint8_t phys = 0U;
    uint8_t active;
    hal_status_t rc;

    rc = IohwabDev_ReadDin(c->route, &phys, now);
    if (rc == HAL_ERR_NOT_READY) {
        /* 接缝只在"**MUX 已选通、未到期**"时返回它 —— 这是作业的**正常一步**，
         * 不该计入"让出"，也不该推进采样周期。 */
        return SMP_DEFER;
    }
    if (rc == HAL_ERR_BUSY) {
        /* 组被别的通道占着：本轮让出（调度器本该避免，留作安全网）。
         * 器件失效已被接缝改写成 HARDWARE，所以这里不会吞错（iohwab_dev.h @ref seam_status）。 */
        s_stats.sample_busy++;
        return SMP_DEFER;
    }
    if (rc != HAL_OK) {
        publish_err(idx, rc, now);
        return SMP_ERR;
    }

    active = to_logical(c, phys);

    /* ★ 采样中断（主循环停顿/被高优先级占用）后旧候选作废：
     *   "上次采样在 100 ms 前"不等于"这段电平已经稳定 100 ms"。 */
    /* ★ 阈值必须用**该信号实际的服务间隔**（`expect_ms`），不能用 `period_ms`：
     *   MUX 信号的采样间隔是 `(2K+1)×period`（等轮转），用 period*3 会让每次采样
     *   都被判成"采样中断"→ 候选作废 → 只要 debounce_ms>0 就**永远发布不出来**。
     *   这是"配置里明明写了去抖、现场却一直 INIT/STALE"的那类缺陷。 */
    if ((rt->last_sample_ms != 0U) &&
        ((now - rt->last_sample_ms) > (rt->expect_ms * 3U))) {
        rt->cand_valid = 0U;
    }
    rt->last_sample_ms = now;

    if ((rt->cand_valid == 0U) || (active != rt->raw_active)) {
        rt->raw_active = active;
        rt->raw_since_ms = now;
        rt->cand_valid = 1U;
        if (active != rt->stable_active) {
            s_stats.debounce_rej++;         /* 候选与已确认值不同：计一次 */
        }
        if (c->debounce_ms != 0U) {
            return SMP_DONE;                 /* 有窗口：等它稳（硬件已读到） */
        }
        /* ★ 窗口为 0 = 立即确认，不能再多等一次采样（否则"不去抖"也晚一拍） */
    } else if ((now - rt->raw_since_ms) < (uint32_t)c->debounce_ms) {
        return SMP_DONE;                     /* 未达稳定窗口（硬件已读到） */
    }

    /* ★ `sampled_at_ms` 必须**每次成功采样**都刷新，而 `seq` 只在"值变化"时 ++。
     *   两者语义不同：`max_age` 判的是"**采样**是否中断"，不是"值多久没变"。
     *   写错的表现（板级实测）：按键一直松开 → 值永不变 → 时刻不更新 →
     *   100 ms 后永远 STALE，业务拿不到有效输入。 */
    if (active == rt->stable_active) {
        rt->err = 0U;
        rt->sampled_at_ms = now;
        if (rt->has_published == 0U) {
            publish_ok(idx, (int32_t)active, now);   /* 首采建立基线 */
        }
        return SMP_DONE;
    }
    rt->stable_active = active;
    publish_ok(idx, (int32_t)active, now);
    return SMP_DONE;
}

static sample_res_t sample_ain(uint16_t idx, uint32_t now)
{
    const cfg_io_signal_t *c = &cfg_io_signals(NULL)[idx];
    uint16_t raw = 0U;
    int32_t milli = 0;
    hal_status_t rc;

    rc = IohwabDev_ReadAin(c->route, &raw, now);
    if (rc == HAL_ERR_NOT_READY) {
        return SMP_DEFER;           /* 同 sample_din：作业正常一步 */
    }
    if (rc == HAL_ERR_BUSY) {
        s_stats.sample_busy++;
        return SMP_DEFER;
    }
    if (rc != HAL_OK) {
        publish_err(idx, rc, now);
        return SMP_ERR;
    }
    if (scale_i32(raw, c->cal_scale_num, c->cal_scale_den, &milli) != 0) {
        publish_err(idx, HAL_ERR_OVERFLOW, now);
        return SMP_ERR;
    }
    publish_ok(idx, milli, now);
    return SMP_DONE;
}

/**
 * @brief 更新输入质量（**每轮都调**，保证 STALE 及时；与是否到期采样无关）
 */
static void update_quality(uint16_t idx, uint32_t now)
{
    const cfg_io_signal_t *c = &cfg_io_signals(NULL)[idx];
    iohwab_rt_t *rt = &s_rt[idx];

    if (c->enabled == 0U) {
        rt->err = 0U;
        rt->has_published = 0U;
        return;                            /* 质量对外映射成 DISABLED */
    }
    if (rt->err != 0U) {
        return;                            /* ERROR：不随时间降级 */
    }
    if (rt->has_published == 0U) {
        return;                            /* INIT：无历史，超龄也不算 STALE */
    }
    if ((now - rt->sampled_at_ms) > (uint32_t)c->max_age_ms) {
        s_stats.stale++;                   /* 由 Read 侧按此判 STALE */
    }
}

void IoHwAb_MainFunction(void)
{
    uint16_t num = 0U;
    uint16_t i;
    uint32_t now;
    uint8_t g;

    if (s_inited == 0U) {
        return;
    }
    now = Com_Port_NowMs();
    (void)cfg_io_signals(&num);

    /* ── 阶段 1：本周期有哪些 MUX 通道到期 ── */
    for (g = 0U; g < s_mux_groups; g++) {
        s_scan_due[g] = 0U;
    }
    for (i = 0U; i < num; i++) {
        const cfg_io_signal_t *c = &cfg_io_signals(NULL)[i];
        const iohwab_muxref_t *mr = &s_muxref[i];

        if (mr->gid >= s_mux_groups) {
            continue;
        }
        /* ★ 禁用或输出方向**不进 due**：阶段 3 会跳过它们，作业永远完不成，
         *   轮转指针就卡在这个通道上 —— 同组其它通道会**永久**拿不到组。
         *   这条是"看起来只是少采一路"的那类缺陷，实际是整组失效。 */
        if ((c->enabled == 0U) || (c->dir == (uint8_t)CFG_IO_DIR_DO)) {
            continue;
        }
        if ((int32_t)(now - s_rt[i].next_due_ms) < 0) {
            continue;
        }
        s_scan_due[mr->gid] |= (uint8_t)(1U << mr->ch);
    }

    /* ── 阶段 2：每组只选一个通道，且**粘住**未完成的那个 ──
     *   粘住要防的是这一种时序：pick 时只有 A 到期 → 选通 A（作业跨两个周期）；
     *   下一个周期 B 才到期，而 B 在轮转顺序里排在 A 前面 → 重算会把 pick 改成 B，
     *   接缝对"组正在等 A 稳定"回 BUSY ⇒ A 永远做不完、B 也拿不到组（互锁）。
     *   A 的 `next_due` 在完成前不会推进，所以只要 pick 不变，它一定还在 due 里。
     *   判据：`test_iohwab_dev` S10 E 段（组 1：3 通道，周期 10/5/100 ms、
     *   settle 3 ms、步长 1 ms）。去掉这段"粘住"后 `sample_busy` 立刻增长、
     *   400 ms 内完成的作业数从 ~60 掉到 ~17 —— 该场景是照仿真结果设计的。 */
    for (g = 0U; g < s_mux_groups; g++) {
        uint8_t due = s_scan_due[g];
        uint8_t prev = s_scan_pick[g];
        uint8_t k;

        if (due == 0U) {
            s_scan_pick[g] = IOHWAB_MUX_NONE;
            continue;
        }
        if (s_scan_done[g] != 0U) {
            s_scan_done[g] = 0U;
            /* 指针只需越过**刚完成的那个通道**，不必从旧指针 +1 ——
             * 两者在"到期集合跳过若干通道"时会分叉，导致同一通道被反复挑中。 */
            s_scan_turn[g] = (uint8_t)((s_scan_last_ch[g] + 1U) % (uint8_t)IOHWAB_MUX_CH_MAX);
            prev = IOHWAB_MUX_NONE;
        }
        if ((prev != IOHWAB_MUX_NONE) && ((due & (uint8_t)(1U << prev)) != 0U)) {
            s_scan_pick[g] = prev;          /* 上一轮的作业还没完成：继续它 */
            continue;
        }
        s_scan_pick[g] = IOHWAB_MUX_NONE;
        for (k = 0U; k < (uint8_t)IOHWAB_MUX_CH_MAX; k++) {
            uint8_t ch = (uint8_t)((s_scan_turn[g] + k) % (uint8_t)IOHWAB_MUX_CH_MAX);

            if ((due & (uint8_t)(1U << ch)) != 0U) {
                s_scan_pick[g] = ch;
                break;
            }
        }
    }

    /* ── 阶段 3：采样。MUX 信号只有被选中的通道才动硬件/推进周期 ── */
    for (i = 0U; i < num; i++) {
        const cfg_io_signal_t *c = &cfg_io_signals(NULL)[i];
        const iohwab_muxref_t *mr = &s_muxref[i];
        iohwab_rt_t *rt = &s_rt[i];
        sample_res_t res;

        if (c->dir == (uint8_t)CFG_IO_DIR_DO) {
            continue;                      /* 输出无采样；执行在 Write 内同步完成 */
        }
        if (c->enabled == 0U) {
            continue;                      /* 配置禁用：连采样都不做（评审 P1-3） */
        }
        update_quality(i, now);

        if ((int32_t)(now - rt->next_due_ms) < 0) {
            continue;                      /* 未到期（用有符号差避免回绕误判） */
        }
        if (mr->gid < s_mux_groups) {
            if (s_scan_pick[mr->gid] != mr->ch) {
                s_scan_defer[mr->gid]++;    /* 本轮没轮到：**不推进周期**，下轮优先它 */
                continue;
            }
        }
        res = (c->dir == (uint8_t)CFG_IO_DIR_DI) ? sample_din(i, now) : sample_ain(i, now);
        if (res == SMP_DEFER) {
            if (mr->gid < s_mux_groups) {
                s_scan_defer[mr->gid]++;
            }
            continue;                       /* 稳定中：下轮继续同一个通道 */
        }
        /* ★ DONE 与 ERR 都算"这次作业结束了"：错误不释放轮转的话，
         *   一个持续报错的通道会把指针钉在自己身上，同组其它通道被它拖着走。 */
        if (((res == SMP_DONE) || (res == SMP_ERR)) &&
            (mr->gid < s_mux_groups) && (s_scan_done[mr->gid] == 0U)) {
            s_scan_done[mr->gid] = 1U;      /* 同一通道的多个信号只记一次作业 */
            s_scan_last_ch[mr->gid] = mr->ch;
            if (res == SMP_DONE) {
                s_scan_served[mr->gid] = now;
                s_scan_rounds[mr->gid]++;
            }
        }
        rt->next_due_ms = now + (uint32_t)c->period_ms;
    }
}

/* ══════════════════════════════════════════════════════════════
 * 读快照
 * ══════════════════════════════════════════════════════════════ */

uint16_t IoHwAb_FindById(uint16_t signal_id)
{
    uint16_t num = 0U;
    uint16_t i;

    (void)cfg_io_signals(&num);
    for (i = 0U; i < num; i++) {
        if (cfg_io_signals(NULL)[i].id == signal_id) {
            return i;
        }
    }
    return IOHWAB_IDX_NONE;
}

hal_status_t IoHwAb_Read(uint16_t signal_id, iohwab_sample_t *out)
{
    uint16_t idx;
    const cfg_io_signal_t *c;
    const iohwab_rt_t *rt;
    uint32_t now;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (out == NULL) {
        return HAL_ERR_PARAM;
    }
    idx = IoHwAb_FindById(signal_id);
    if (idx == IOHWAB_IDX_NONE) {
        return HAL_ERR_PARAM;
    }
    c = &cfg_io_signals(NULL)[idx];
    rt = &s_rt[idx];

    out->value = rt->value;
    out->last_error = rt->err;
    out->sampled_at_ms = rt->sampled_at_ms;
    out->seq = rt->seq;

    if (c->enabled == 0U) {
        out->quality = (uint8_t)IOHWAB_Q_DISABLED;
    } else if (rt->err != 0U) {
        out->quality = (uint8_t)IOHWAB_Q_ERROR;
    } else if (rt->has_published == 0U) {
        out->quality = (uint8_t)IOHWAB_Q_INIT;
    } else {
        now = Com_Port_NowMs();
        out->quality = ((now - rt->sampled_at_ms) > (uint32_t)c->max_age_ms)
                       ? (uint8_t)IOHWAB_Q_STALE : (uint8_t)IOHWAB_Q_VALID;
    }
    return HAL_OK;
}

/* ══════════════════════════════════════════════════════════════
 * 输出
 * ══════════════════════════════════════════════════════════════ */

/** @brief 故障处理（注入与真实检测共用这一条路径） */
static hal_status_t on_fault(uint16_t idx, uint8_t diag)
{
    const cfg_io_signal_t *c = &cfg_io_signals(NULL)[idx];
    iohwab_rt_t *rt = &s_rt[idx];
    uint8_t action;

    if (c->dir != (uint8_t)CFG_IO_DIR_DO) {
        return HAL_ERR_PARAM;
    }
    action = (diag == 1U) ? c->diag_action_short : c->diag_action_open;

    s_stats.faults++;
    rt->diag = diag;
    rt->fault_gen++;                    /* 故障**事件**计数（含 KEEP/重复注入），不是闭锁次数 */
    rt->forced_at_ms = Com_Port_NowMs();

    if (action == (uint8_t)CFG_IO_DIAG_FORCE_SAFE) {
        /* ★ 硬件级动作：**自己**立即写安全值，不等业务（p45 "立即熄灭"） */
        int32_t safe_logical = (c->safe_value != 0) ? 1 : 0;

        rt->latched = 1U;               /* 闭锁与"是否关断成功"无关：先锁上 */
        /* ★ 必须走接缝：扩展器输出的 `pin == NULL`，直写 Dio 会永远失败且不碰器件
         *   —— 那就成了"强制的安全动作在扩展器上根本不执行"（N 轮 P0-7）。 */
        if (IohwabDev_WriteDout(c->route, to_phys(c, safe_logical)) == HAL_OK) {
            rt->applied_value = safe_logical;
            rt->applied_gen = output_gen(c->route);
            rt->out_state = (uint8_t)IOHWAB_OUT_LOCKED;
            /* 关断成功必须清掉上一次的写失败码，否则诊断一直报"输出故障"，
             * 而复位的唯一手段是再写一次——与 IoHwAb_Write 的成功路径口径一致。 */
            rt->out_err = 0U;
            return HAL_OK;
        }
        /* ★ 关断写失败：绝不能报"已执行"。闭锁仍有效（后续 ON 照样被抑制），
         *   但执行状态必须是 UNKNOWN，且把失败**上报给调用方**
         *   —— 否则台架/业务只看到"已强制安全"，而灯还亮着（评审 P1-1 路径 1）。 */
        s_stats.write_err++;
        rt->out_err = (uint16_t)(-HAL_ERR_HARDWARE);
        rt->out_state = (uint8_t)IOHWAB_OUT_UNKNOWN;
        return HAL_ERR_HARDWARE;
    }
    /* KEEP：保持输出继续执行（p45 §6.9.2 掉灯），只记诊断。
     * ★ 不得改 `out_state`：它表达的是"最近一次执行是否可信"，
     *   而 KEEP 什么都没执行 —— 从 UNKNOWN 改成 APPLIED 就是凭空伪造
     *   （评审 P1-1 路径 2：UNKNOWN → KEEP → 同值去重跳过重试）。 */
    return HAL_OK;
}

hal_status_t IoHwAb_Write(uint16_t signal_id, int32_t value, bool *suppressed)
{
    uint16_t idx;
    const cfg_io_signal_t *c;
    const cfg_io_route_t  *r;
    const cfg_io_resource_t *res;
    iohwab_rt_t *rt;

    if (suppressed != NULL) {
        *suppressed = false;
    }
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    idx = IoHwAb_FindById(signal_id);
    if (idx == IOHWAB_IDX_NONE) {
        return HAL_ERR_PARAM;
    }
    c = &cfg_io_signals(NULL)[idx];
    rt = &s_rt[idx];
    if (c->dir != (uint8_t)CFG_IO_DIR_DO) {
        return HAL_ERR_PARAM;
    }
    if (c->enabled == 0U) {
        return HAL_ERR_NOT_READY;       /* 配置禁用：不许驱动引脚（评审 P1-3） */
    }
    /* BOOL 只允许 0/1（PHYS_MILLI 写输出 T29a 不支持，生成期已拒） */
    if ((value != 0) && (value != 1)) {
        return HAL_ERR_PARAM;
    }

    /* ★ 每次合法写都重置"本次是否被抑制"：否则上一次的 supp=1 会残留到
     *   这次成功写里（去重成功分支直接 return，不会清标志）。 */
    rt->suppressed = 0U;

    rt->request_seq++;
    s_stats.write_req++;

    if (rt->latched != 0U) {
        rt->out_state = (uint8_t)IOHWAB_OUT_LOCKED;
        if (value != 0) {
            /* ON 被抑制；**OFF 放行**（安全方向） */
            rt->suppressed = 1U;
            if (suppressed != NULL) {
                *suppressed = true;
            }
            s_stats.suppressed++;
            return HAL_ERR_NOT_READY;
        }
    }

    /* ★ 值没变且未闭锁：直接成功，**不写寄存器**。
     *   这个优化必须在硬件层做（这里知道 `applied_value`），不能放在 RTE：
     *   RTE 若按"已提交副本相同"跳过，闭锁期间就看不到 suppressed、
     *   重新授权后也不会恢复（板级实测：`writes` 从 11 万降到几百）。
     *
     * ★★ 但"值没变"只证明**我们上次写过这个值**，不证明**器件现在还是这个值**：
     *    扩展器被 NACK 后 `recover()` 会重配方向与锁存，引脚可能已经变了。
     *    所以去重还必须比对**器件代际** —— 代际变了就当"没写过"（N 轮 P0-5）。 */
    {
        uint32_t gen = output_gen(c->route);

        if ((rt->latched == 0U) && (rt->out_state == (uint8_t)IOHWAB_OUT_APPLIED) &&
            (rt->applied_value == value) && (rt->applied_gen == gen) &&
            (gen != IOHWAB_GEN_UNKNOWN)) {
            rt->applied_seq = rt->request_seq;
            return HAL_OK;
        }
        rt->applied_gen = gen;          /* 下面真要写了：先记下本次依据的代际 */
    }

    (void)r;
    (void)res;
    if (IohwabDev_WriteDout(c->route, to_phys(c, value)) != HAL_OK) {
        s_stats.write_err++;
        rt->out_err = (uint16_t)(-HAL_ERR_HARDWARE);
        rt->out_state = (uint8_t)IOHWAB_OUT_UNKNOWN;   /* 写失败：不伪造 applied */
        return HAL_ERR_HARDWARE;
    }

    s_stats.writes++;               /* 真正落到引脚 */
    rt->req_value = value;
    rt->applied_value = value;
    rt->applied_seq = rt->request_seq;
    rt->suppressed = 0U;
    rt->out_err = 0U;
    rt->out_state = (uint8_t)IOHWAB_OUT_APPLIED;
    return HAL_OK;
}

hal_status_t IoHwAb_GetMuxStat(uint8_t gid, iohwab_mux_stat_t *out)
{
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((out == NULL) || (gid >= s_mux_groups)) {
        return HAL_ERR_PARAM;
    }
    out->rounds = s_scan_rounds[gid];
    out->defer = s_scan_defer[gid];
    out->served_at_ms = s_scan_served[gid];
    out->last_ch = s_scan_last_ch[gid];
    out->pick = s_scan_pick[gid];
    out->turn = s_scan_turn[gid];
    out->due_mask = s_scan_due[gid];
    return HAL_OK;
}

uint8_t IoHwAb_IsReady(void)
{
    return s_inited;
}

hal_status_t IoHwAb_GetOutputStatus(uint16_t signal_id, iohwab_out_status_t *out)
{
    uint16_t idx;
    const iohwab_rt_t *rt;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (out == NULL) {
        return HAL_ERR_PARAM;
    }
    idx = IoHwAb_FindById(signal_id);
    if ((idx == IOHWAB_IDX_NONE) || (cfg_io_signals(NULL)[idx].dir != (uint8_t)CFG_IO_DIR_DO)) {
        return HAL_ERR_PARAM;
    }
    rt = &s_rt[idx];
    out->state = rt->out_state;
    out->diag = rt->diag;
    out->suppressed = rt->suppressed;
    out->reserved = 0U;
    out->fault_generation = rt->fault_gen;
    out->reserved2 = 0U;
    out->applied_value = rt->applied_value;
    out->request_seq = rt->request_seq;
    out->applied_seq = rt->applied_seq;
    out->forced_at_ms = rt->forced_at_ms;
    out->last_error = rt->out_err;
    return HAL_OK;
}

hal_status_t IoHwAb_ReauthorizeOutput(uint16_t signal_id)
{
    uint16_t idx;
    iohwab_rt_t *rt;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    idx = IoHwAb_FindById(signal_id);
    if ((idx == IOHWAB_IDX_NONE) || (cfg_io_signals(NULL)[idx].dir != (uint8_t)CFG_IO_DIR_DO)) {
        return HAL_ERR_PARAM;
    }
    rt = &s_rt[idx];
    if (rt->latched == 0U) {
        return HAL_ERR_NOT_READY;        /* 没闭锁，不需要授权 */
    }
    if (cfg_io_signals(NULL)[idx].enabled == 0U) {
        return HAL_ERR_NOT_READY;        /* 禁用输出没有"可授权"的含义 */
    }
    rt->latched = 0U;
    rt->diag = 0U;                       /* 诊断结论随授权清除；代际保留 */
    rt->suppressed = 0U;
    /* ★ 授权只解除"重放禁令"，**不**恢复执行可信度：关断时写成功过、但此刻引脚
     *   是否还是那个值并不知道（外力、短路可能仍在）。所以置 UNKNOWN，
     *   让下一次写真的落到硬件，而不是被"值没变"去重跳过（评审 P1-1 路径 3）。 */
    rt->out_state = (uint8_t)IOHWAB_OUT_UNKNOWN;
    s_stats.reauth++;
    return HAL_OK;
}

hal_status_t IoHwAb_InjectFault(uint16_t signal_id, uint8_t diag)
{
    uint16_t idx;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((diag != 1U) && (diag != 2U)) {
        return HAL_ERR_PARAM;
    }
    idx = IoHwAb_FindById(signal_id);
    if (idx == IOHWAB_IDX_NONE) {
        return HAL_ERR_PARAM;
    }
    /* ★ 不校验 `diag_faults`：注入模拟的是"硬件报了一个事件"，
     *   而 `diag_faults` 表达的是"要求硬件检测哪些" —— 两件事。
     *   处理动作仍按 `diag_action_*` 走完整路径（含强制安全 + 闭锁 + 代际）。 */
    return on_fault(idx, diag);
}

void IoHwAb_GetStats(iohwab_stats_t *out)
{
    if (out != NULL) {
        *out = s_stats;
    }
}
