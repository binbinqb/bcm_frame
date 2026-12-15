/**
 * @file    iohwab_dev.c
 * @brief   IoHwAb ↔ 器件层接缝（组作业：一次选通服务整组本通道的全部 COM）
 *
 * @details N 轮评审（7 P0）后重做。关键决定：
 *          1. **作业而不是单次读**：`job_step(gid, ch)` 一次选通，把该组**所有片**的
 *             COM 都读进结果缓存；同组同通道的多个信号共享结果，不会互相
 *             "完成"对方的选通（P0-2）。
 *          2. **真实完成后起算**：`ready_at = now + ticks + 1`；多出的 1 ms 覆盖
 *             select 本身的 GPIO/I²C 耗时（ms 时基的保守量化，P0-1）。
 *          3. **作业有期限与终态**：到期未读 → EXPIRED（上抛 TIMEOUT 并有界收尾）；
 *             令牌失效 → UNKNOWN（上抛 HARDWARE）；不把故障伪装成等待（P0-3/P0-4）。
 *          4. 只有"已选通、未到期"返回 NOT_READY；其余错误原样上抛。
 *
 *          V2.1 补两条（N 轮 P0-3/P1-1）：
 *          5. **扩展器按周期批读**：同一 `now_ms` 内，同一实例只发一次 I²C 读，
 *             结果（成功或失败）都缓存 —— 否则 16 位扩展器接 8 个信号就是 8 次总线事务，
 *             且失败时会在一个周期内被重试 8 次（对已 NACK 的器件是纯浪费）。
 *          6. **器件未就绪 ≠ 正在稳定**：`pca9555` 的 NOT_READY 在本层改写为 HARDWARE，
 *             避免上层把"器件坏了"当"还没好"吞掉。
 *
 * @author  binbina
 * @version V2.2.0
 *
 * @ingroup bsw_io
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 首版：逐信号两阶段（N 轮判定不成立，未提交） |
 * | V2.0.0 | 2026-10-30 | binbina | 重做为组作业：整组 COM 批次、期限/终态、真实完成起算 |
 * | V2.1.0 | 2026-10-30 | binbina | 扩展器周期批读缓存；未就绪→HARDWARE；新增 `IohwabDev_OutputGen` |
 * | V2.2.0 | 2026-10-30 | binbina | 新增 `IohwabDev_ExpCanDetectOpen`（上拉能力判定） |
 */

#include "iohwab_dev.h"

#include <stddef.h>

#include "hal_adc.h"
#include "hal_dio.h"
#include "periph/cfg_io.h"
#include "rs2260.h"
#if defined(CONFIG_PCA9555)
#include "pca9555.h"
#endif

#define IOHWAB_MUX_MAX   (8U)
#define IOHWAB_CHIP_MAX  (16U)
#define IOHWAB_EXP_MAX   (8U)

#if defined(CONFIG_RS2260)
/** @brief 作业状态 */
#define JOB_IDLE    (0U)
#define JOB_WAIT    (1U)    /**< 已选通、未到期 */
#define JOB_READY   (2U)    /**< COM 已读齐，可分发 */
#define JOB_EXPIRED (3U)    /**< 超过期限（下次 Start 重来） */
#define JOB_UNKNOWN (4U)    /**< 选择失败/令牌失效，硬件状态未知 */

/** @brief 作业期限（ms）：先固定 1 s，配置化前作为有界性的硬约束 */
#define IOHWAB_JOB_LEASE_MS  (1000U)

/** @brief 一个组的作业 */
typedef struct {
    rs2260_token_t tok;
    uint32_t ready_at_ms;
    uint32_t expire_at_ms;
    uint16_t com_val[IOHWAB_CHIP_MAX];  /**< 各片 COM 原始值 */
    uint8_t  com_ok[IOHWAB_CHIP_MAX];  /**< 1=该片本次读到 */
    uint32_t result_at_ms;              /**< 结果所属周期（同周期内多信号共享，跨周期必须重读） */
    uint8_t  channel;
    uint8_t  state;
} mux_job_t;

static mux_job_t                 s_job[IOHWAB_MUX_MAX];
static const cfg_io_mux_group_t *s_grp;
static const cfg_io_mux_chip_t  *s_chip;
static uint16_t                  s_mux_num;
static uint16_t                  s_chip_num;
#endif /* CONFIG_RS2260 */

#if defined(CONFIG_PCA9555)
/**
 * @brief 扩展器输入缓存（**按周期**）
 * @note  `at_ms == now_ms` 即视为本周期已读过；失败也缓存，避免对已 NACK 的器件反复重试。
 */
typedef struct {
    uint32_t at_ms;
    uint16_t bits;
    int16_t  rc;
    uint8_t  valid;
} exp_cache_t;

static exp_cache_t s_exp_cache[IOHWAB_EXP_MAX];

/** @brief 扩展器实例数（Init 时从 cfg 取；越界一律拒绝，不猜） */
static uint16_t s_exp_num;
#endif /* CONFIG_PCA9555 */

#if defined(CONFIG_RS2260)
/** @brief 组生效稳定 tick（组/片取 max，再 +1 覆盖选择本身耗时） */
static uint32_t settle_ticks(const cfg_io_mux_group_t *g)
{
    uint16_t eff = g->settle_us;
    uint16_t i;

    for (i = 0U; i < g->chip_num; i++) {
        uint16_t s = s_chip[g->chip_first + i].settle_us;
        if (s > eff) {
            eff = s;
        }
    }
    return rs2260_settle_ms_ticks(eff) + 1U;
}

/** @brief 读一个 COM 端点（PIN 或 ADC） */
static hal_status_t read_com(const cfg_io_resource_t *res, uint16_t *raw)
{
    if (res->type == (uint8_t)CFG_IO_RES_ADC) {
        return hal_adc_read_raw(res->instance, res->phys_ch, raw);
    }
    if (res->type == (uint8_t)CFG_IO_RES_PIN) {
        bool level = false;
        hal_status_t rc = hal_dio_read(res->pin, &level);
        if (rc != HAL_OK) {
            return rc;
        }
        *raw = (level != false) ? 1U : 0U;
        return HAL_OK;
    }
    return HAL_ERR_PARAM;
}
#endif /* CONFIG_RS2260 */

#if defined(CONFIG_PCA9555)
/**
 * @brief 读一个扩展器的输入端口（**同周期只发一次 I²C**）
 *
 * @param[in]  id      扩展器实例
 * @param[in]  now_ms  当前周期时刻
 * @param[out] bits    16 位输入
 *
 * @return 与 `pca9555_read_inputs` 同，但 `HAL_ERR_NOT_READY`（器件失效/需 recover）
 *         被改写为 `HAL_ERR_HARDWARE` —— 见头文件 @ref seam_status。
 *
 * @note   缓存键是 `now_ms` 而不是"调用序号"：`IoHwAb_MainFunction` 一轮只取一次
 *         `now`，所以同一轮内所有 EXP 信号共享一次总线读；下一轮自然刷新。
 */
static hal_status_t exp_read_bits(uint8_t id, uint32_t now_ms, uint16_t *bits)
{
    hal_status_t rc;
    uint16_t v = 0U;

    if (id >= (uint8_t)s_exp_num) {
        return HAL_ERR_PARAM;
    }
    if ((s_exp_cache[id].valid != 0U) && (s_exp_cache[id].at_ms == now_ms)) {
        if (s_exp_cache[id].rc != (int16_t)HAL_OK) {
            return (hal_status_t)s_exp_cache[id].rc;
        }
        *bits = s_exp_cache[id].bits;
        return HAL_OK;
    }
    rc = pca9555_read_inputs(id, &v);
    if (rc == HAL_ERR_NOT_READY) {
        rc = HAL_ERR_HARDWARE;      /* 器件失效：不许伪装成"还没好" */
    }
    s_exp_cache[id].at_ms = now_ms;
    s_exp_cache[id].rc = (int16_t)rc;
    s_exp_cache[id].bits = (rc == HAL_OK) ? v : 0U;
    s_exp_cache[id].valid = 1U;
    if (rc != HAL_OK) {
        return rc;
    }
    *bits = v;
    return HAL_OK;
}
#endif /* CONFIG_PCA9555 */

#if defined(CONFIG_RS2260)
/** @brief 把作业里所有片的 COM 读齐（单片的失败不拖垮整组，按片标记） */
static void job_read_all(uint8_t gid)
{
    const cfg_io_mux_group_t *g = &s_grp[gid];
    mux_job_t *j = &s_job[gid];
    uint16_t rn = 0U;
    uint8_t i;

    (void)cfg_io_resources(&rn);
    for (i = 0U; i < g->chip_num; i++) {
        const cfg_io_mux_chip_t *chip = &s_chip[g->chip_first + i];
        const cfg_io_resource_t *res;
        uint16_t raw = 0U;

        if (chip->com_resource >= rn) {
            j->com_ok[i] = 0U;
            continue;
        }
        res = &cfg_io_resources(NULL)[chip->com_resource];
        if (read_com(res, &raw) == HAL_OK) {
            j->com_val[i] = raw;
            j->com_ok[i] = 1U;
        } else {
            j->com_ok[i] = 0U;
        }
    }
    j->state = JOB_READY;
}
#endif /* CONFIG_RS2260 */

hal_status_t IohwabDev_Init(void)
{
    uint16_t gn = 0U;
    uint16_t cn = 0U;
    uint16_t en = 0U;
    const cfg_io_mux_group_t *grp;
    const cfg_io_mux_chip_t  *chip;
    uint8_t i;

    /* ★ 三张表**无条件**读一遍：数量本身就是判据（"cfg 里有组、但驱动没编进来"
     *   必须拒绝启动，而不是静默跳过）。只有指针的保存才受编译开关控制。 */
    grp = cfg_io_mux_groups(&gn);
    chip = cfg_io_mux_chips(&cn);
    (void)cfg_io_expanders(&en);
#if defined(CONFIG_RS2260)
    s_grp = grp;
    s_chip = chip;
    s_mux_num = gn;
    s_chip_num = cn;
#else
    (void)grp;
    (void)chip;
#endif
#if defined(CONFIG_PCA9555)
    s_exp_num = en;
#endif
    if (gn > (uint16_t)IOHWAB_MUX_MAX) {
        return HAL_ERR_PARAM;
    }
    if (en > (uint16_t)IOHWAB_EXP_MAX) {
        return HAL_ERR_PARAM;
    }
    /* ★ 组容量必须在这里挡住：`job_read_all()` 按 `chip_num` 写 `com_val[]/com_ok[]`，
     *   而这两个数组是 `IOHWAB_CHIP_MAX` 定长的。cfg 写错（或未来放宽
     *   `CFG_IO_MUX_CHIP_MAX_PER_GROUP`）就是**数组越界写**，不是"少读几片"。 */
#if defined(CONFIG_RS2260)
    {
        uint16_t k;

        for (k = 0U; k < (uint16_t)gn; k++) {
            const cfg_io_mux_group_t *g = &s_grp[k];

            if ((g->chip_num == 0U) || (g->chip_num > (uint8_t)IOHWAB_CHIP_MAX) ||
                ((uint16_t)(g->chip_first + g->chip_num) > cn)) {
                return HAL_ERR_PARAM;
            }
        }
    }
#endif
    if ((gn != 0U) || (cn != 0U)) {
#if defined(CONFIG_RS2260)
        hal_status_t rc = rs2260_init();
        if ((rc != HAL_OK) && (rc != HAL_ERR_ALREADY_INIT)) {
            return rc;
        }
#else
        return HAL_ERR_PARAM;       /* 有组但驱动未编入：宁愿拒绝启动 */
#endif
    }
    if (en != 0U) {
#if defined(CONFIG_PCA9555)
        hal_status_t rc = pca9555_init();
        if ((rc != HAL_OK) && (rc != HAL_ERR_ALREADY_INIT)) {
            return rc;
        }
#else
        return HAL_ERR_PARAM;
#endif
    }
#if defined(CONFIG_RS2260)
    for (i = 0U; i < IOHWAB_MUX_MAX; i++) {
        s_job[i].state = JOB_IDLE;
        s_job[i].channel = 0U;
    }
#else
    (void)i;
#endif
#if defined(CONFIG_PCA9555)
    for (i = 0U; i < IOHWAB_EXP_MAX; i++) {
        s_exp_cache[i].valid = 0U;   /* 复位后第一次读必须真的发总线 */
    }
#endif
    return HAL_OK;
}

#if defined(CONFIG_RS2260)
/**
 * @brief 推进（或启动）一个组的作业
 * @retval HAL_OK 结果可读；HAL_ERR_NOT_READY 需等待；其它=失败终态
 */
static hal_status_t job_step(uint8_t gid, uint8_t ch, uint32_t now_ms)
{
    const cfg_io_mux_group_t *g = &s_grp[gid];
    mux_job_t *j = &s_job[gid];
    hal_status_t rc;

    if (j->state == JOB_READY) {
        if (j->channel != ch) {
            j->state = JOB_IDLE;        /* 换通道：旧结果作废 */
        } else if (j->result_at_ms == now_ms) {
            return HAL_OK;              /* 同周期内多信号共享这一批 COM 值 */
        } else {
            /* ★ 跨周期必须**重读 COM**（通道没变，不需要重新选通）。
             *   若在这里直接返回 OK，值会被永久冻结在第一次采到的电平上 ——
             *   只用一个通道时输入就再也不刷新了。 */
            if (rs2260_ready(gid, &j->tok, now_ms * 1000U) != RS2260_READY_OK) {
                (void)rs2260_disable(gid);
                j->state = JOB_UNKNOWN;
                return HAL_ERR_HARDWARE;
            }
            job_read_all(gid);
            j->result_at_ms = now_ms;
            return HAL_OK;
        }
    }
    if ((j->state == JOB_EXPIRED) || (j->state == JOB_UNKNOWN)) {
        j->state = JOB_IDLE;            /* 允许下一次 Start 重来 */
    }
    if (j->state == JOB_WAIT) {
        if (j->channel != ch) {
            return HAL_ERR_BUSY;        /* 别的通道正在用这一组 */
        }
        if ((int32_t)(now_ms - j->ready_at_ms) < 0) {
            return HAL_ERR_NOT_READY;
        }
        if ((int32_t)(now_ms - j->expire_at_ms) >= 0) {
            (void)rs2260_disable(gid);
            j->state = JOB_EXPIRED;
            return HAL_ERR_TIMEOUT;     /* 有界：不让组被永久占住 */
        }
        if (rs2260_ready(gid, &j->tok, now_ms * 1000U) != RS2260_READY_OK) {
            (void)rs2260_disable(gid);
            j->state = JOB_UNKNOWN;
            return HAL_ERR_HARDWARE;    /* 令牌失效/未知：不伪装成等待 */
        }
        job_read_all(gid);
        j->result_at_ms = now_ms;
        return HAL_OK;
    }

    /* 启动新作业 */
    {
        rs2260_token_t tok;
        rc = rs2260_select(gid, ch, &tok);
        if (rc != HAL_OK) {
            j->state = JOB_UNKNOWN;
            return rc;
        }
        rc = rs2260_settle_from(gid, &tok, now_ms * 1000U);
        if (rc != HAL_OK) {
            (void)rs2260_disable(gid);
            j->state = JOB_UNKNOWN;
            return rc;
        }
        j->tok = tok;
        j->channel = ch;
        j->ready_at_ms = now_ms + settle_ticks(g);
        j->expire_at_ms = j->ready_at_ms + IOHWAB_JOB_LEASE_MS;
        j->state = JOB_WAIT;
        return HAL_ERR_NOT_READY;
    }
}

/** @brief 从作业结果取某片的 COM 值 */
static hal_status_t job_take(uint8_t gid, uint16_t dev, uint8_t ch, uint16_t *raw)
{
    mux_job_t *j = &s_job[gid];
    uint8_t idx;

    if (j->channel != ch) {
        return HAL_ERR_PARAM;
    }
    if ((dev < s_grp[gid].chip_first) || (dev >= (uint16_t)(s_grp[gid].chip_first + s_grp[gid].chip_num))) {
        return HAL_ERR_PARAM;
    }
    idx = (uint8_t)(dev - s_grp[gid].chip_first);
    if (j->com_ok[idx] == 0U) {
        return HAL_ERR_HARDWARE;        /* 该片本次没读到：不返回 0 */
    }
    *raw = j->com_val[idx];
    return HAL_OK;
}
#endif /* CONFIG_RS2260 */

hal_status_t IohwabDev_ReadDin(uint16_t route_idx, uint8_t *phys, uint32_t now_ms)
{
    const cfg_io_route_t *r;
    const cfg_io_resource_t *res;
    uint16_t rn = 0U;
    uint16_t raw = 0U;
    hal_status_t rc;

#if !defined(CONFIG_RS2260)
    (void)raw;              /* 无 MUX 时只有 DIRECT/EXP 分支会用到它以外的东西 */
#endif

    if (phys == NULL) {
        return HAL_ERR_PARAM;
    }
    (void)cfg_io_routes(&rn);
    if (route_idx >= rn) {
        return HAL_ERR_PARAM;
    }
    r = &cfg_io_routes(NULL)[route_idx];
    (void)cfg_io_resources(&rn);
    if (r->resource >= rn) {
        return HAL_ERR_PARAM;
    }
    res = &cfg_io_resources(NULL)[r->resource];

    if (r->path == (uint8_t)CFG_IO_PATH_DIRECT_DIN) {
        bool lv = false;
        if (res->pin == NULL) {
            return HAL_ERR_PARAM;
        }
        rc = hal_dio_read(res->pin, &lv);
        if (rc == HAL_OK) {
            *phys = (lv != false) ? 1U : 0U;
        }
        return rc;
    }
    if (r->path == (uint8_t)CFG_IO_PATH_EXP_DIN) {
#if defined(CONFIG_PCA9555)
        uint16_t bits = 0U;
        rc = exp_read_bits(res->instance, now_ms, &bits);
        if (rc == HAL_OK) {
            *phys = (uint8_t)((bits >> (res->phys_ch & 0x0FU)) & 1U);
        }
        return rc;
#else
        return HAL_ERR_PARAM;
#endif
    }
#if defined(CONFIG_RS2260)
    if (r->path == (uint8_t)CFG_IO_PATH_MUX_DIN) {
        const cfg_io_mux_chip_t *chip;
        if (r->device >= s_chip_num) {
            return HAL_ERR_PARAM;
        }
        chip = &s_chip[r->device];
        rc = job_step(chip->group, r->channel, now_ms);
        if (rc != HAL_OK) {
            return rc;
        }
        rc = job_take(chip->group, r->device, r->channel, &raw);
        if (rc != HAL_OK) {
            return rc;
        }
        *phys = (uint8_t)(raw & 1U);
        return HAL_OK;
    }
#endif
    return HAL_ERR_PARAM;
}

hal_status_t IohwabDev_ReadAin(uint16_t route_idx, uint16_t *raw, uint32_t now_ms)
{
    const cfg_io_route_t *r;
    const cfg_io_resource_t *res;
    uint16_t rn = 0U;
    hal_status_t rc;

#if !defined(CONFIG_RS2260)
    (void)rc;
#endif

    if (raw == NULL) {
        return HAL_ERR_PARAM;
    }
    (void)cfg_io_routes(&rn);
    if (route_idx >= rn) {
        return HAL_ERR_PARAM;
    }
    r = &cfg_io_routes(NULL)[route_idx];
    (void)cfg_io_resources(&rn);
    if (r->resource >= rn) {
        return HAL_ERR_PARAM;
    }
    res = &cfg_io_resources(NULL)[r->resource];

    if (r->path == (uint8_t)CFG_IO_PATH_DIRECT_AIN) {
        if (res->type != (uint8_t)CFG_IO_RES_ADC) {
            return HAL_ERR_PARAM;
        }
        return hal_adc_read_raw(res->instance, res->phys_ch, raw);
    }
#if defined(CONFIG_RS2260)
    if (r->path == (uint8_t)CFG_IO_PATH_MUX_AIN) {
        const cfg_io_mux_chip_t *chip;
        if (r->device >= s_chip_num) {
            return HAL_ERR_PARAM;
        }
        chip = &s_chip[r->device];
        rc = job_step(chip->group, r->channel, now_ms);
        if (rc != HAL_OK) {
            return rc;
        }
        return job_take(chip->group, r->device, r->channel, raw);
    }
#endif
    return HAL_ERR_PARAM;
}

hal_status_t IohwabDev_WriteDout(uint16_t route_idx, uint8_t phys)
{
    const cfg_io_route_t *r;
    const cfg_io_resource_t *res;
    uint16_t rn = 0U;

    (void)cfg_io_routes(&rn);
    if (route_idx >= rn) {
        return HAL_ERR_PARAM;
    }
    r = &cfg_io_routes(NULL)[route_idx];
    (void)cfg_io_resources(&rn);
    if (r->resource >= rn) {
        return HAL_ERR_PARAM;
    }
    res = &cfg_io_resources(NULL)[r->resource];

    if (r->path == (uint8_t)CFG_IO_PATH_DIRECT_DOUT) {
        if (res->pin == NULL) {
            return HAL_ERR_PARAM;
        }
        return hal_dio_write(res->pin, (phys != 0U));
    }
#if !defined(CONFIG_PCA9555)
    (void)res;
#endif
    if (r->path == (uint8_t)CFG_IO_PATH_EXP_DOUT) {
#if defined(CONFIG_PCA9555)
        uint16_t bit = (uint16_t)(1U << (res->phys_ch & 0x0FU));
        hal_status_t rc = pca9555_write_outputs(res->instance, (phys != 0U) ? bit : 0U, bit);
        /* 同 exp_read_bits：器件未就绪是**故障**，不是"还没好" */
        return (rc == HAL_ERR_NOT_READY) ? HAL_ERR_HARDWARE : rc;
#else
        return HAL_ERR_PARAM;
#endif
    }
    return HAL_ERR_PARAM;
}

hal_status_t IohwabDev_OutputGen(uint16_t route_idx, uint32_t *gen)
{
    const cfg_io_route_t *r;
    const cfg_io_resource_t *res;
    uint16_t rn = 0U;

    if (gen == NULL) {
        return HAL_ERR_PARAM;
    }
    (void)cfg_io_routes(&rn);
    if (route_idx >= rn) {
        return HAL_ERR_PARAM;
    }
    r = &cfg_io_routes(NULL)[route_idx];
    (void)cfg_io_resources(&rn);
    if (r->resource >= rn) {
        return HAL_ERR_PARAM;
    }
    res = &cfg_io_resources(NULL)[r->resource];

    if (r->path == (uint8_t)CFG_IO_PATH_DIRECT_DOUT) {
        *gen = 0U;          /* MCU 引脚没有"器件复位"这回事 */
        return HAL_OK;
    }
#if !defined(CONFIG_PCA9555)
    (void)res;
#endif
    if (r->path == (uint8_t)CFG_IO_PATH_EXP_DOUT) {
#if defined(CONFIG_PCA9555)
        pca9555_status_t st;
        hal_status_t rc;

        if (res->instance >= (uint8_t)s_exp_num) {
            return HAL_ERR_PARAM;
        }
        rc = pca9555_get_status(res->instance, &st);
        if (rc != HAL_OK) {
            return rc;
        }
        *gen = (uint32_t)st.generation;
        return HAL_OK;
#else
        return HAL_ERR_PARAM;
#endif
    }
    return HAL_ERR_PARAM;
}

hal_status_t IohwabDev_ExpCanDetectOpen(uint8_t instance, uint8_t *ok)
{
    if (ok == NULL) {
        return HAL_ERR_PARAM;
    }
#if defined(CONFIG_PCA9555)
    {
        pca9555_caps_t caps;
        hal_status_t rc;

        if (instance >= (uint8_t)s_exp_num) {
            return HAL_ERR_PARAM;
        }
        rc = pca9555_get_caps(instance, &caps);
        if (rc != HAL_OK) {
            return rc;
        }
        *ok = (caps.open_detect != 0U) ? 1U : 0U;
        return HAL_OK;
    }
#else
    (void)instance;
    return HAL_ERR_PARAM;
#endif
}

uint8_t IohwabDev_MuxBusy(uint8_t gid)
{
#if defined(CONFIG_RS2260)
    if (gid >= (uint8_t)s_mux_num) {
        return 0U;
    }
    return (s_job[gid].state == JOB_WAIT) ? 1U : 0U;
#else
    (void)gid;
    return 0U;
#endif
}
