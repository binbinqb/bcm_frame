/**
 * @file    hal_cmu_cvm014x.c
 * @brief   CVM014x CMU 时钟监测平台实现
 * 要点（遵循 00-编码规则）：
 * - 唯一 include SDK 的地方；门控时钟使能与频率查询复用 hal_clock，
 * 不在本文件重复建 ClockDrv 句柄（时钟所有权在 hal_clock）。
 * - 采用 SDK 封装 API（CmuDrv_*），不直接写寄存器。
 * - 门限 highRefFreq/lowRefFreq 按 cfg 表 dev_pct 自动计算，
 * 参考钟与例程一致均为 SIRC，内部固定补偿 6 个监测钟。
 * - 三个被监测通道（PLL/FIRC/SOSC）按一张 cfg 表统一配置，
 * 超限动作由 cfg 表 event 决定：OFF / INT / RESET。
 * 中断分发：
 * 本文件定义三个中断服务（CMU_Pll_Handler 等，覆盖向量表默认弱符号），
 * 在 ISR 内做 SDK 动作（停检测+清标志），并回调 hal_cmu_dispatch 置故障
 * 锁存 + 调用户回调。上层处理完调用 hal_cmu_clear 恢复监测。
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，hal_cmu_dispatch 先校验通道号再访问 s_cmu |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stddef.h>

#include "hal_cmu.h"
#include "hal_clock.h"
#include "hal_irq.h"
#include "periph/cfg_cmu.h"

#include "drivers/cmu/cmu_drv.h"
#include "drivers/cpu/cva/CVM014x.h"

/* 私有状态 */
/* CVM014x 三个 CMU 通道的寄存器地址与中断号（序号与 hal_cmu_ch_t 对齐） */
static CmuRegType * const s_cmu_reg[HAL_CMU_CH_NUM] =
{
    CMU_PLL,    /* HAL_CMU_CH_PLL  */
    CMU_FIRC,   /* HAL_CMU_CH_FIRC */
    CMU_SOSC,   /* HAL_CMU_CH_SOSC */
};

static const IRQn_Type s_cmu_irq[HAL_CMU_CH_NUM] =
{
    CMU_Pll_IRQn,    /* HAL_CMU_CH_PLL  */
    CMU_Firc_IRQn,   /* HAL_CMU_CH_FIRC */
    CMU_Sosc_IRQn,   /* HAL_CMU_CH_SOSC */
};

/* SDK 驱动对象（每通道一个，CmuDrv_Init 绑定寄存器） */
static CmuDrvType s_cmu[HAL_CMU_CH_NUM];

/* 通道运行上下文：由 cfg 表驱动，仅存事件动作与回调（表内可全为 const） */
typedef struct {
    bool            inited;   /* 该通道已绑定并配置 */
    bool            running;  /* 该通道当前是否在监测 */
    hal_cmu_event_t event;    /* 超限动作 */
    hal_cmu_cb_t    cb;       /* 超限回调 */
} cmu_rt_t;

static cmu_rt_t s_rt[HAL_CMU_CH_NUM];

/* 故障锁存：ISR 置位，hal_cmu_is_fault 读取，hal_cmu_clear 清除 */
static struct { bool high; bool low; } s_fault[HAL_CMU_CH_NUM];

/* 通道辅助映射 */
static bool cmu_ch_valid(hal_cmu_ch_t ch)
{
    /* 枚举无符号越界只需查上界（HAL_CMU_CH_PLL=0 恒成立） */
    return ((uint32_t)ch <= (uint32_t)HAL_CMU_CH_SOSC);
}

/* 通道 → 被监测时钟名（用于 hal_clock_get_freq 取频率） */
static hal_clock_name_t cmu_mon_clk(hal_cmu_ch_t ch)
{
    static const hal_clock_name_t t[HAL_CMU_CH_NUM] =
    {
        HAL_CLOCK_PLL, HAL_CLOCK_FIRC, HAL_CLOCK_SOSC
    };
    return t[(uint32_t)ch];
}

/* 通道 → CMU 模块门控时钟名（用于 hal_clock_configure 使能门控） */
static hal_clock_name_t cmu_gate_clk(hal_cmu_ch_t ch)
{
    static const hal_clock_name_t t[HAL_CMU_CH_NUM] =
    {
        HAL_CLOCK_CMU_PLL, HAL_CLOCK_CMU_FIRC, HAL_CLOCK_CMU_SOSC
    };
    return t[(uint32_t)ch];
}

/* 单通道配置（绑定 SDK 句柄 + 算门限 + 使能） */

/**
 * @brief 配置单个 CMU 监测通道
 * @param [in] ch 目标通道
 * @param [in] cfg cfg_cmu 表项
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM 通道越界 / dev_pct 非法（0 或 >50）
 * @retval HAL_ERR_HARDWARE 模块时钟使能/频率查询失败
 */
static hal_status_t cmu_ch_configure(hal_cmu_ch_t ch, const hal_cmu_cfg_item_t *cfg)
{
    uint32_t            mon_hz = 0U;
    uint32_t            ref_hz = 0U;
    uint32_t            ref_cnt;
    uint32_t            dev;
    uint32_t            high_th;
    uint32_t            low_th;
    double              ratio;
    CmuDrv_ConfigType   ccfg;

    if ((!cmu_ch_valid(ch)) || (cfg->dev_pct == 0U) || (cfg->dev_pct > 50U)) {
        return HAL_ERR_PARAM;
    }

    /* 绑定寄存器句柄 */
    CmuDrv_Init(&s_cmu[ch], (struct _CmuRegType_ *)s_cmu_reg[ch]);

    /* 使能 CMU 通道模块时钟（经 hal_clock 配置表，仅门控，唯一真源） */
    if (hal_clock_enable(cmu_gate_clk(ch), NULL) != HAL_OK) {
        return HAL_ERR_HARDWARE;
    }

    /* 取被监测钟频率与参考钟(SIRC)频率，两者必须都能读到 */
    if ((hal_clock_get_freq(cmu_mon_clk(ch), &mon_hz) != HAL_OK) || (mon_hz == 0U)) {
        return HAL_ERR_HARDWARE;
    }
    if ((hal_clock_get_freq(HAL_CLOCK_SIRC, &ref_hz) != HAL_OK) || (ref_hz == 0U)) {
        return HAL_ERR_HARDWARE;
    }

    ref_cnt = (cfg->ref_cnt == 0U) ? 5000u : cfg->ref_cnt;
    dev     = cfg->dev_pct;

    /* 门限：理想=mon/ref*ref_cnt，偏差 ±dev%，内部耗 6 个监测钟（对齐 SDK 例程） */
    ratio     = (double)mon_hz / (double)ref_hz;
    high_th   = (uint32_t)(ratio * (double)ref_cnt * (double)(100u + dev) / 100.0 + 6.0);
    low_th    = (uint32_t)(ratio * (double)ref_cnt * (double)(100u - dev) / 100.0 - 6.0);

    /* 事件动作：OFF=不动作 / INT=中断 / RESET=复位 */
    CmuDrv_GetDefaultConfig(&ccfg);
    ccfg.refClkCnt    = ref_cnt;
    ccfg.highRefFreq  = high_th;
    ccfg.lowRefFreq   = low_th;

    if (cfg->event == HAL_CMU_EVENT_RESET) {
        ccfg.highFreqEventSt = CMUDRV_DISABLE_INT_ENABLE_RST;
        ccfg.lowFreqEventSt  = CMUDRV_DISABLE_INT_ENABLE_RST;
    } else if (cfg->event == HAL_CMU_EVENT_INT) {
        ccfg.highFreqEventSt = CMUDRV_ENABLE_INT_DISABLE_RST;
        ccfg.lowFreqEventSt  = CMUDRV_ENABLE_INT_DISABLE_RST;
    } else { /* HAL_CMU_EVENT_OFF */
        ccfg.highFreqEventSt = CMUDRV_DISABLE_INT_AND_RST;
        ccfg.lowFreqEventSt  = CMUDRV_DISABLE_INT_AND_RST;
    }
    CmuDrv_Configure(&s_cmu[ch], &ccfg);

    /* 采用中断动作的通道开启 NVIC（优先级由 hal_irq_init 按 cfg_irq 表统一配置） */
    if (cfg->event == HAL_CMU_EVENT_INT) {
        hal_irq_enable((uint16_t)s_cmu_irq[ch]);
    }

    /* 记录运行上下文（拷贝，避免长期依赖 cfg 表指针） */
    s_rt[ch].inited  = true;
    s_rt[ch].running = false;
    s_rt[ch].event   = cfg->event;
    s_rt[ch].cb      = cfg->cb;
    s_fault[ch].high = false;
    s_fault[ch].low  = false;
    return HAL_OK;
}

/* 中断分发（被三个 CMU ISR 调用） */
static void hal_cmu_dispatch(hal_cmu_ch_t ch)
{
    bool high;
    bool low;

    if (!cmu_ch_valid(ch)) {
        return;
    }
    high = CmuDrv_IsFreqHighEventAcvt(&s_cmu[ch]);
    low  = CmuDrv_IsFreqLowEventAcvt(&s_cmu[ch]);

    /* 停检测并清 SDK 标志，抑制持续触发（对齐 SDK 例程） */
    CmuDrv_EnableFreqCheck(&s_cmu[ch], false);
    CmuDrv_ClearFreqHighEventFlag(&s_cmu[ch]);
    CmuDrv_ClearFreqLowEventFlag(&s_cmu[ch]);

    /* 锁存故障，供上层轮询 */
    s_fault[ch].high = high;
    s_fault[ch].low  = low;
    s_rt[ch].running = false;

    {
        hal_err_t err;

        err.code     = HAL_ERR_CMU_CLOCK_LOST;
        err.instance = (uint8_t)ch;
        err.extra    = high ? 1U : 2U;      /* 1=高频超差  2=低频超差 */
        HAL_ERROR_HANDLER(HAL_ERR_CMU_CLOCK_LOST, err);
    }

    /* 通知用户回调（短小） */
    if (s_rt[ch].cb != NULL) {
        s_rt[ch].cb(ch, high);
    }
}

/* 三个 CMU 中断服务（覆盖向量表默认弱符号） */
void CMU_Pll_Handler(void)
{
    hal_cmu_dispatch(HAL_CMU_CH_PLL);
}

void CMU_Firc_Handler(void)
{
    hal_cmu_dispatch(HAL_CMU_CH_FIRC);
}

void CMU_Sosc_Handler(void)
{
    hal_cmu_dispatch(HAL_CMU_CH_SOSC);
}

/* 公共 API 实现 */

/**
 * @brief 初始化并启动 CMU 监测（按 cfg_cmu 表配置各通道）
 * @return @ref hal_status_t
 * @retval HAL_OK 全部使能通道配置成功
 * @retval HAL_ERR_PARAM cfg 表项参数非法（dev_pct 越界）
 * @retval HAL_ERR_HARDWARE 通道模块时钟使能/频率查询失败
 */
hal_status_t hal_cmu_init(void)
{
    uint16_t i;

    for (i = 0U; i < HAL_CMU_CH_NUM; i++) {
        s_rt[i].inited  = false;
        s_rt[i].running = false;
        s_fault[i].high = false;
        s_fault[i].low  = false;
    }

    /* 按 cfg_cmu 表逐通道配置，任一使能通道失败即上报 */
    for (i = 0U; i < (uint16_t)hal_cmu_cfg_num; i++) {
        const hal_cmu_cfg_item_t *it = &hal_cmu_cfg[i];

        if (!cmu_ch_valid(it->ch)) {
            continue;
        }
        {
            hal_status_t ret = cmu_ch_configure(it->ch, it);
            if (ret != HAL_OK) {
                return ret;   /* 透传具体错误码 */
            }
        }
        /* 表内使能的通道立即开始监测 */
        if (it->enable) {
            CmuDrv_EnableFreqCheck(&s_cmu[it->ch], true);
            s_rt[it->ch].running = true;
        }
    }
    return HAL_OK;
}

/**
 * @brief 单独启动某通道监测
 * @param [in] ch 目标通道
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（含已运行时的幂等返回）
 * @retval HAL_ERR_PARAM 通道号越界
 * @retval HAL_ERR_NOT_INIT 该通道未经 init 配置
 */
hal_status_t hal_cmu_start(hal_cmu_ch_t ch)
{
    if (!cmu_ch_valid(ch)) {
        return HAL_ERR_PARAM;
    }
    if (!s_rt[ch].inited) {
        return HAL_ERR_NOT_INIT;
    }

    /* 已运行时为幂等返回 */
    if (!s_rt[ch].running) {
        CmuDrv_EnableFreqCheck(&s_cmu[ch], true);
        s_rt[ch].running = true;
    }
    return HAL_OK;
}

/**
 * @brief 停止某通道监测
 * @param [in] ch 目标通道
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（含已停止时的幂等返回）
 * @retval HAL_ERR_PARAM 通道号越界
 * @retval HAL_ERR_NOT_INIT 该通道未经 init 配置
 */
hal_status_t hal_cmu_stop(hal_cmu_ch_t ch)
{
    if (!cmu_ch_valid(ch)) {
        return HAL_ERR_PARAM;
    }
    if (!s_rt[ch].inited) {
        return HAL_ERR_NOT_INIT;
    }

    CmuDrv_EnableFreqCheck(&s_cmu[ch], false);
    s_rt[ch].running = false;
    return HAL_OK;
}

/**
 * @brief 读取某通道是否发生超限故障
 * @param [in] ch 目标通道
 * @param [out] high 输出：频率偏高标志（可为 NULL）
 * @param [out] low 输出：频率偏低标志（可为 NULL）
 * @param [out] fault 输出：综合故障标志（可为 NULL）
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（无故障也返回 HAL_OK，看 fault 取值）
 * @retval HAL_ERR_PARAM 通道号越界
 */
hal_status_t hal_cmu_is_fault(hal_cmu_ch_t ch, bool *high, bool *low, bool *fault)
{
    if (!cmu_ch_valid(ch)) {
        return HAL_ERR_PARAM;
    }

    if (high != NULL) {
        *high = s_fault[ch].high;
    }
    if (low != NULL) {
        *low = s_fault[ch].low;
    }
    if (fault != NULL) {
        *fault = (s_fault[ch].high || s_fault[ch].low);
    }
    return HAL_OK;
}

/**
 * @brief 清除某通道故障标志并恢复监测
 * @param [in] ch 目标通道
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM 通道号越界
 * @retval HAL_ERR_NOT_INIT 该通道未经 init 配置
 */
hal_status_t hal_cmu_clear(hal_cmu_ch_t ch)
{
    if (!cmu_ch_valid(ch)) {
        return HAL_ERR_PARAM;
    }
    if (!s_rt[ch].inited) {
        return HAL_ERR_NOT_INIT;
    }

    /* 清 SDK 标志 + 本地锁存 */
    CmuDrv_ClearFreqHighEventFlag(&s_cmu[ch]);
    CmuDrv_ClearFreqLowEventFlag(&s_cmu[ch]);
    s_fault[ch].high = false;
    s_fault[ch].low  = false;

    /* 恢复监测（仅当事件动作非 RESET，防止复位后此处再开） */
    if ((s_rt[ch].event != HAL_CMU_EVENT_RESET) && (!s_rt[ch].running)) {
        CmuDrv_EnableFreqCheck(&s_cmu[ch], true);
        s_rt[ch].running = true;
    }
    return HAL_OK;
}