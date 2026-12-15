/**
 * @file    rs2260.c
 * @brief   RS2260 组级选择协议实现（无 COM 采样、无资源锁、无时钟）
 *
 * @details 实现在这里只记**关键决定**，设计依据见 `10-设计/T36-RS2260器件驱动与选择事务-草案.md`：
 *
 *          1. **先置 UNKNOWN 再动硬件**：进入选择序列前就把状态标成未知、通道置无效。
 *             中途任何一根写失败，都不会留下"看起来选中了"的假象。
 *          2. **失败必有界收尾**：把可控 INH 全部拉高；收尾错误单独保存，不覆盖主错误。
 *          3. **同通道幂等只在"已选通"时成立**：状态是 UNKNOWN/IDLE 时必须重新执行完整序列，
 *             否则失败后的重试会跳过硬件动作。
 *          4. **令牌三元组**（代际/序号/通道）用于拒绝旧登记；`disable` 使通道无效，
 *             `invalidate` 递增代际（不写硬件）。
 *          5. **状态数组按固定软件上限分配**，组数在运行时从 cfg 取；这样同一份驱动
 *             在主机用例与目标板上行为一致，不受 cfg 表长宏的编译期耦合影响。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @ingroup devices
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 首版：组级选择 + 令牌 + 8 态就绪 + 部分失败/收尾隔离 |
 */

#include "rs2260.h"

#include <stddef.h>

#include "periph/cfg_io.h"

/** @brief 组数软件上限（RAM 容量，不是硬件事实；cfgcheck 保证实际组数 ≤ 本值） */
#define RS2260_MAX_GROUPS   (8U)

/** @brief 一个组的运行时状态（RAM，不在 cfg 里） */
typedef struct {
    uint16_t generation;        /**< 代际 */
    uint16_t selection_seq;     /**< 选择序号 */
    uint16_t settle_us;         /**< 生效稳定时间 = max(组, 片) */
    uint32_t marked_at_us;      /**< 登记的完成时刻 */
    int16_t  main_error;        /**< 主错误（完整 HAL 码） */
    int16_t  cleanup_error;     /**< 收尾错误 */
    uint8_t  state;             /**< @ref rs2260_state_t */
    uint8_t  channel;           /**< 当前通道 */
    uint8_t  fail_step;         /**< @ref rs2260_step_t */
    uint8_t  fail_pin;          /**< 失败定位 */
    uint8_t  disconnect_proven; /**< 1=可控 INH 已全高 */
    uint8_t  marked;            /**< 1=已登记完成时刻 */
} rs2260_rt_t;

static rs2260_rt_t               s_rt[RS2260_MAX_GROUPS];
static const cfg_io_mux_group_t *s_grp;
static const cfg_io_mux_chip_t  *s_chip;
static uint16_t                  s_gn;
static uint8_t                   s_inited;

/* ── 内部：下标 → 运行时状态（越界返回 NULL）──────────────────── */
static rs2260_rt_t *st_of(uint8_t gid)
{
    if (gid < s_gn) {
        return &s_rt[gid];
    }
    return NULL;
}

/** @brief 同组是否至少有一个可控 INH（TIED 组恒为 0） */
static uint8_t inh_count(const cfg_io_mux_group_t *g)
{
    uint8_t i;
    uint8_t n = 0U;

    if (g->inh_mode == (uint8_t)CFG_IO_INH_GROUP) {
        return (g->inh != NULL) ? 1U : 0U;
    }
    if (g->inh_mode == (uint8_t)CFG_IO_INH_PER_CHIP) {
        for (i = 0U; i < g->chip_num; i++) {
            if (s_chip[g->chip_first + i].inh != NULL) {
                n++;
            }
        }
    }
    return n;
}

/** @brief 把组内所有可控 INH 写成同一电平；失败时回填定位 */
static hal_status_t inh_write_all(const cfg_io_mux_group_t *g, bool level, uint8_t *fail_pin)
{
    uint8_t i;
    hal_status_t err;

    if (g->inh_mode == (uint8_t)CFG_IO_INH_GROUP) {
        err = hal_dio_write(g->inh, level);
        if (err != HAL_OK) {
            *fail_pin = RS2260_PIN_INH_GROUP;
        }
        return err;
    }
    if (g->inh_mode == (uint8_t)CFG_IO_INH_PER_CHIP) {
        for (i = 0U; i < g->chip_num; i++) {
            const cfg_io_mux_chip_t *chip = &s_chip[g->chip_first + i];
            if (chip->inh == NULL) {
                continue;   /* 该片硬接 GND，不可控 */
            }
            err = hal_dio_write(chip->inh, level);
            if (err != HAL_OK) {
                *fail_pin = (uint8_t)(g->chip_first + i);
                return err;
            }
        }
    }
    return HAL_OK;
}

/** @brief 写 C/B/A（MSB 先写；写序不是合同，见 T36 §5） */
static hal_status_t addr_write(const cfg_io_mux_group_t *g, uint8_t ch,
                               uint8_t *fail_step, uint8_t *fail_pin)
{
    hal_status_t err;

    err = hal_dio_write(g->addr_c, ((ch >> 2U) & 1U) != 0U);
    if (err != HAL_OK) {
        *fail_step = (uint8_t)RS2260_STEP_ABC_C;
        *fail_pin = RS2260_PIN_ADDR_C;
        return err;
    }
    err = hal_dio_write(g->addr_b, ((ch >> 1U) & 1U) != 0U);
    if (err != HAL_OK) {
        *fail_step = (uint8_t)RS2260_STEP_ABC_B;
        *fail_pin = RS2260_PIN_ADDR_B;
        return err;
    }
    err = hal_dio_write(g->addr_a, (ch & 1U) != 0U);
    if (err != HAL_OK) {
        *fail_step = (uint8_t)RS2260_STEP_ABC_A;
        *fail_pin = RS2260_PIN_ADDR_A;
        return err;
    }
    return HAL_OK;
}

/** @brief 失败收尾：标记未知、作废证据、有界拉高 INH、错误分开保存 */
static void fail_to_unknown(rs2260_rt_t *st, const cfg_io_mux_group_t *g,
                            uint8_t step, uint8_t pin, hal_status_t err,
                            rs2260_token_t *tok)
{
    uint8_t cleanup_pin = RS2260_PIN_NONE;
    hal_status_t cleanup_err;

    st->state = (uint8_t)RS2260_ST_UNKNOWN;
    st->channel = RS2260_CH_NONE;
    st->marked = 0U;
    st->main_error = (int16_t)err;
    st->fail_step = step;
    st->fail_pin = pin;

    cleanup_err = inh_write_all(g, true, &cleanup_pin);
    if (cleanup_err != HAL_OK) {
        /* 只记清理错误：主失败阶段/引脚**不覆盖**，否则事后无法定位第一现场 */
        st->cleanup_error = (int16_t)cleanup_err;
    }
    (void)cleanup_pin;

    if (tok != NULL) {
        tok->generation = st->generation;
        tok->selection_seq = st->selection_seq;
        tok->channel = RS2260_CH_NONE;
        tok->reserved = 0U;
    }
}

/** @brief cfg 自洽性校验（T36 §8.2 的 I2/I4/I7 与基本指针检查） */
static hal_status_t validate_cfg(void)
{
    uint16_t gn = 0U;
    uint16_t cn = 0U;
    uint16_t rn = 0U;
    uint8_t gi;

    s_grp = cfg_io_mux_groups(&gn);
    s_chip = cfg_io_mux_chips(&cn);
    s_gn = gn;

    if (gn > (uint16_t)RS2260_MAX_GROUPS) {
        return HAL_ERR_PARAM;   /* 超出驱动软件上限 */
    }
    if (gn == 0U) {
        return (cn == 0U) ? HAL_OK : HAL_ERR_PARAM;
    }
    if ((s_grp == NULL) || (s_chip == NULL) || (cn == 0U)) {
        return HAL_ERR_PARAM;
    }

    (void)cfg_io_resources(&rn);

    for (gi = 0U; gi < (uint8_t)gn; gi++) {
        const cfg_io_mux_group_t *g = &s_grp[gi];
        uint16_t first;
        uint16_t last;
        uint8_t ci;

        if ((g->settle_us == 0U) || (g->chan_mask == 0U)) {
            return HAL_ERR_PARAM;
        }
        if ((g->addr_a == NULL) || (g->addr_b == NULL) || (g->addr_c == NULL)) {
            return HAL_ERR_PARAM;
        }
        if ((g->addr_a == g->addr_b) || (g->addr_a == g->addr_c) || (g->addr_b == g->addr_c)) {
            return HAL_ERR_PARAM;
        }
        if (g->chip_num == 0U) {
            return HAL_ERR_PARAM;
        }
        first = g->chip_first;
        last = (uint16_t)(first + g->chip_num);
        if ((last > cn) || (last < first)) {
            return HAL_ERR_PARAM;
        }
        /* I4：INH 模式与字段合法性 */
        if (g->inh_mode == (uint8_t)CFG_IO_INH_TIED) {
            if (g->inh != NULL) {
                return HAL_ERR_PARAM;
            }
        } else if (g->inh_mode == (uint8_t)CFG_IO_INH_GROUP) {
            if (g->inh == NULL) {
                return HAL_ERR_PARAM;
            }
        } else if (g->inh_mode == (uint8_t)CFG_IO_INH_PER_CHIP) {
            if (g->inh != NULL) {
                return HAL_ERR_PARAM;
            }
        } else {
            return HAL_ERR_PARAM;
        }

        for (ci = 0U; ci < g->chip_num; ci++) {
            const cfg_io_mux_chip_t *chip = &s_chip[first + ci];
            const cfg_io_resource_t *res;

            if (chip->group != gi) {
                return HAL_ERR_PARAM;   /* I2：区间与 group 反向不一致 */
            }
            if (chip->com_resource >= rn) {
                return HAL_ERR_PARAM;
            }
            if ((g->inh_mode == (uint8_t)CFG_IO_INH_TIED) ||
                (g->inh_mode == (uint8_t)CFG_IO_INH_GROUP)) {
                if (chip->inh != NULL) {
                    return HAL_ERR_PARAM;
                }
            }
            /* PER_CHIP：inh 可空（该片硬接）或非空（可控），两者都合法 */

            /* 控制脚不得与 COM 复用（COM 为 PIN 时） */
            res = &cfg_io_resources(NULL)[chip->com_resource];
            if ((res->type == (uint8_t)CFG_IO_RES_PIN) && (res->pin != NULL)) {
                if ((res->pin == g->addr_a) || (res->pin == g->addr_b) || (res->pin == g->addr_c)) {
                    return HAL_ERR_PARAM;
                }
                if ((g->inh != NULL) && (res->pin == g->inh)) {
                    return HAL_ERR_PARAM;
                }
                if ((chip->inh != NULL) && (res->pin == chip->inh)) {
                    return HAL_ERR_PARAM;
                }
            }
        }
    }
    return HAL_OK;
}

/* ══════════════════════════════════════════════════════════════
 * 对外接口
 * ══════════════════════════════════════════════════════════════ */

hal_status_t rs2260_init(void)
{
    hal_status_t err;
    uint8_t gi;

    if (s_inited != 0U) {
        return HAL_ERR_ALREADY_INIT;
    }
    err = validate_cfg();
    if (err != HAL_OK) {
        return err;
    }
    if (s_gn == 0U) {
        s_inited = 1U;      /* 空配置：成功且不做任何 HAL 动作 */
        return HAL_OK;
    }

    for (gi = 0U; gi < (uint8_t)s_gn; gi++) {
        const cfg_io_mux_group_t *g = &s_grp[gi];
        uint16_t eff = g->settle_us;
        uint8_t pin = RS2260_PIN_NONE;
        uint8_t ci;

        for (ci = 0U; ci < g->chip_num; ci++) {
            uint16_t s = s_chip[g->chip_first + ci].settle_us;
            if (s > eff) {
                eff = s;
            }
        }
        s_rt[gi].generation = 1U;
        s_rt[gi].selection_seq = 0U;
        s_rt[gi].state = (uint8_t)RS2260_ST_IDLE;
        s_rt[gi].channel = RS2260_CH_NONE;
        s_rt[gi].marked = 0U;
        s_rt[gi].settle_us = eff;
        s_rt[gi].disconnect_proven = 0U;
        s_rt[gi].main_error = 0;
        s_rt[gi].cleanup_error = 0;
        s_rt[gi].fail_step = (uint8_t)RS2260_STEP_NONE;
        s_rt[gi].fail_pin = RS2260_PIN_NONE;
        s_rt[gi].marked_at_us = 0U;

        err = inh_write_all(g, true, &pin);
        if (err != HAL_OK) {
            return err;     /* 未置 s_inited，允许重试 */
        }
        s_rt[gi].disconnect_proven = (inh_count(g) != 0U) ? 1U : 0U;
    }
    s_inited = 1U;
    return HAL_OK;
}

hal_status_t rs2260_select(uint8_t gid, uint8_t ch, rs2260_token_t *tok)
{
    rs2260_rt_t *st;
    const cfg_io_mux_group_t *g;
    hal_status_t err;
    uint8_t step = (uint8_t)RS2260_STEP_NONE;
    uint8_t pin = RS2260_PIN_NONE;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    st = st_of(gid);
    if ((st == NULL) || (tok == NULL)) {
        return HAL_ERR_PARAM;
    }
    if (ch > 7U) {
        return HAL_ERR_PARAM;
    }
    g = &s_grp[gid];
    if (((g->chan_mask >> ch) & 1U) == 0U) {
        return HAL_ERR_PARAM;
    }

    /* 同通道幂等：只在"已选通"时成立；UNKNOWN/IDLE 必须重走完整序列 */
    if ((st->state == (uint8_t)RS2260_ST_SELECTED) && (st->channel == ch)) {
        tok->generation = st->generation;
        tok->selection_seq = st->selection_seq;
        tok->channel = st->channel;
        tok->reserved = 0U;
        return HAL_OK;
    }

    st->state = (uint8_t)RS2260_ST_UNKNOWN;
    st->channel = RS2260_CH_NONE;
    st->marked = 0U;
    st->main_error = 0;
    st->cleanup_error = 0;
    st->fail_step = (uint8_t)RS2260_STEP_NONE;
    st->fail_pin = RS2260_PIN_NONE;

    err = inh_write_all(g, true, &pin);
    if (err != HAL_OK) {
        fail_to_unknown(st, g, (uint8_t)RS2260_STEP_DIS_INH, pin, err, tok);
        return err;
    }
    err = addr_write(g, ch, &step, &pin);
    if (err != HAL_OK) {
        fail_to_unknown(st, g, step, pin, err, tok);
        return err;
    }
    err = inh_write_all(g, false, &pin);
    if (err != HAL_OK) {
        fail_to_unknown(st, g, (uint8_t)RS2260_STEP_EN_INH, pin, err, tok);
        return err;
    }

    st->state = (uint8_t)RS2260_ST_SELECTED;
    st->channel = ch;
    st->selection_seq++;
    st->marked = 0U;
    st->marked_at_us = 0U;
    st->disconnect_proven = 0U;

    tok->generation = st->generation;
    tok->selection_seq = st->selection_seq;
    tok->channel = ch;
    tok->reserved = 0U;
    return HAL_OK;
}

hal_status_t rs2260_settle_from(uint8_t gid, const rs2260_token_t *tok, uint32_t done_us)
{
    rs2260_rt_t *st;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    st = st_of(gid);
    if ((st == NULL) || (tok == NULL)) {
        return HAL_ERR_PARAM;
    }
    if ((st->state != (uint8_t)RS2260_ST_SELECTED) ||
        (tok->channel == RS2260_CH_NONE) ||
        (tok->generation != st->generation) ||
        (tok->selection_seq != st->selection_seq) ||
        (tok->channel != st->channel)) {
        return HAL_ERR_NOT_READY;
    }
    st->marked = 1U;
    st->marked_at_us = done_us;
    return HAL_OK;
}

rs2260_ready_t rs2260_ready(uint8_t gid, const rs2260_token_t *tok, uint32_t now_us)
{
    rs2260_rt_t *st;
    uint32_t elapsed;

    if (s_inited == 0U) {
        return RS2260_READY_NOT_INIT;
    }
    st = st_of(gid);
    if ((st == NULL) || (tok == NULL)) {
        return RS2260_READY_BAD_ARG;
    }
    if (st->state == (uint8_t)RS2260_ST_UNKNOWN) {
        return RS2260_READY_UNKNOWN;
    }
    if ((st->state == (uint8_t)RS2260_ST_IDLE) || (st->channel == RS2260_CH_NONE)) {
        return RS2260_READY_NO_SELECTION;
    }
    if ((tok->generation != st->generation) ||
        (tok->selection_seq != st->selection_seq) ||
        (tok->channel != st->channel)) {
        return RS2260_READY_STALE;
    }
    if (st->marked == 0U) {
        return RS2260_READY_NOT_MARKED;
    }
    elapsed = now_us - st->marked_at_us;    /* uint32 无符号差，回绕安全 */
    if (elapsed < (uint32_t)st->settle_us) {
        return RS2260_READY_NOT_SETTLED;
    }
    return RS2260_READY_OK;
}

bool rs2260_is_ready(uint8_t gid, const rs2260_token_t *tok, uint32_t now_us)
{
    return rs2260_ready(gid, tok, now_us) == RS2260_READY_OK;
}

hal_status_t rs2260_disable(uint8_t gid)
{
    rs2260_rt_t *st;
    const cfg_io_mux_group_t *g;
    uint8_t pin = RS2260_PIN_NONE;
    hal_status_t err;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    st = st_of(gid);
    if (st == NULL) {
        return HAL_ERR_PARAM;
    }
    g = &s_grp[gid];

    if ((st->state == (uint8_t)RS2260_ST_IDLE) && (st->channel == RS2260_CH_NONE) &&
        (st->marked == 0U)) {
        return HAL_OK;      /* 幂等：无写 */
    }

    err = inh_write_all(g, true, &pin);
    st->channel = RS2260_CH_NONE;
    st->marked = 0U;
    if (err != HAL_OK) {
        st->state = (uint8_t)RS2260_ST_UNKNOWN;
        st->main_error = (int16_t)err;
        st->fail_step = (uint8_t)RS2260_STEP_DIS_INH;
        st->fail_pin = pin;
        st->disconnect_proven = 0U;
        return err;
    }
    st->state = (uint8_t)RS2260_ST_IDLE;
    st->main_error = 0;
    st->cleanup_error = 0;
    st->fail_step = (uint8_t)RS2260_STEP_NONE;
    st->fail_pin = RS2260_PIN_NONE;
    st->disconnect_proven = (inh_count(g) != 0U) ? 1U : 0U;
    return HAL_OK;
}

hal_status_t rs2260_invalidate(uint8_t gid)
{
    rs2260_rt_t *st;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    st = st_of(gid);
    if (st == NULL) {
        return HAL_ERR_PARAM;
    }
    st->generation++;
    st->state = (uint8_t)RS2260_ST_IDLE;
    st->channel = RS2260_CH_NONE;
    st->marked = 0U;
    st->marked_at_us = 0U;
    st->main_error = 0;
    st->cleanup_error = 0;
    st->fail_step = (uint8_t)RS2260_STEP_NONE;
    st->fail_pin = RS2260_PIN_NONE;
    st->disconnect_proven = 0U;
    return HAL_OK;
}

hal_status_t rs2260_get_status(uint8_t gid, rs2260_status_t *st_out)
{
    rs2260_rt_t *st;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    st = st_of(gid);
    if ((st == NULL) || (st_out == NULL)) {
        return HAL_ERR_PARAM;
    }
    st_out->generation = st->generation;
    st_out->selection_seq = st->selection_seq;
    st_out->state = st->state;
    st_out->channel = st->channel;
    st_out->fail_step = st->fail_step;
    st_out->fail_pin = st->fail_pin;
    st_out->disconnect_proven = st->disconnect_proven;
    st_out->main_error = st->main_error;
    st_out->cleanup_error = st->cleanup_error;
    st_out->marked_at_us = (st->marked != 0U) ? st->marked_at_us : 0U;
    return HAL_OK;
}

uint32_t rs2260_settle_ms_ticks(uint16_t settle_us)
{
    if (settle_us == 0U) {
        return 0U;
    }
    return ((uint32_t)settle_us + 999U) / 1000U + 1U;
}
