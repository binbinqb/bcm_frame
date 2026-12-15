/**
 * @file    hal_pwm.c
 * @brief   PWM 抽象层 — 表驱动框架 + 动态占空比/频率维护
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，三处查询接口改为先校验参数再判断初始化，保持错误码不变 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_pwm.h"
#include "hal_clock.h"

/* 平台适配层内部接口(仅本层/适配层使用, 不进 hal_pwm.h) */
hal_status_t hal_pwm_cvm014x_init(void);
void         hal_pwm_cvm014x_module_cfg(uint8_t inst, uint32_t period);
void         hal_pwm_cvm014x_ch_cfg(uint8_t inst, uint8_t ch, uint8_t pad,
                                    uint16_t permil, uint32_t period);
void         hal_pwm_cvm014x_enable(uint8_t inst);
void         hal_pwm_cvm014x_duty_write(uint8_t inst, uint8_t ch,
                                        uint16_t permil, uint32_t period);
void         hal_pwm_cvm014x_prd_write(uint8_t inst, uint32_t period);
void         hal_pwm_cvm014x_sync_trig(uint8_t inst);
hal_status_t hal_pwm_cvm014x_prd_get(uint8_t inst, uint32_t *period);
hal_status_t hal_pwm_cvm014x_thr_get(uint8_t inst, uint8_t ch,
                                     uint32_t *thr0, uint32_t *thr1);

/* 内部常量与运行状态 */
#define HAL_PWM_INST_MAX   (5U)    /**< PWMLITE 实例数上限(CVM014x) */
#define HAL_PWM_CH_MAX     (8U)    /**< 每实例通道数上限 */
#define HAL_PWM_PAD_MAX    (8U)    /**< 输出 pad 数上限(PAD_PWM0~7) */
#define HAL_PWM_PERIOD_MIN (2U)
#define HAL_PWM_PERIOD_MAX (0xFFFFFFFEU) /**< period 上限(0xFFFFFFFF 保留) */
#define HAL_PWM_PERMIL_MAX (1000U) /**< 占空比上限(千分比) */

/** @brief cfg 表通道数上限(运行状态数组容量, 超出报 HAL_ERR_PARAM) */
#define HAL_PWM_CH_CFG_MAX (32U)

static bool     s_inited;                     /**< 模块初始化完成标志 */
static uint32_t s_apb_hz;
static uint16_t s_duty[HAL_PWM_CH_CFG_MAX];   /**< 各通道当前占空比 permil */
static uint32_t s_freq[HAL_PWM_INST_MAX];     /**< 各实例当前频率 Hz(0=未用) */
static uint32_t s_period[HAL_PWM_INST_MAX];   /**< 各实例当前 period */
static uint8_t  s_ch_mask[HAL_PWM_INST_MAX];  /**< 各实例已用通道位图 */

/**
 * @brief 按频率换算 period 并校验合法域
 * @param [in] freq_hz 目标频率 Hz(>0)
 * @param [out] period 输出计数值
 * @return true=合法; false=超域(period 越界)
 */
static bool freq_to_period(uint32_t freq_hz, uint32_t *period)
{
    uint32_t p = s_apb_hz / freq_hz;

    if ((p < HAL_PWM_PERIOD_MIN) || (p > HAL_PWM_PERIOD_MAX))
    {
        return false;
    }
    *period = p;
    return true;
}

/**
 * @brief 全表预检（纯计算：不写任何寄存器、不改任何全局状态）
 * @param [out] freq_tmp 各实例频率（[HAL_PWM_INST_MAX]，0=该实例未被使用）
 * @param [out] mask_tmp 各实例已用通道位图（[HAL_PWM_INST_MAX]）
 * @return @ref hal_status_t：HAL_OK / HAL_ERR_PARAM / HAL_ERR_PWM_DUTY_INVALID / HAL_ERR_PWM_FREQ_INVALID
 * @pre `s_apb_hz` 已由 `hal_clock_get_freq()` 取到（纯读，不改硬件）
 * @warning 本函数不得调用任何 `hal_pwm_cvm014x_*`：一经调用就已经改了硬件。
 */
static hal_status_t pwm_table_precheck(uint32_t *freq_tmp, uint8_t *mask_tmp)
{
    uint8_t pad_owner[HAL_PWM_PAD_MAX];
    uint8_t i;

    for (i = 0U; i < HAL_PWM_PAD_MAX; i++)
    {
        pad_owner[i] = 0xFFU;          /* 0xFF = 该 pad 空闲 */
    }
    for (i = 0U; i < HAL_PWM_INST_MAX; i++)
    {
        freq_tmp[i] = 0U;
        mask_tmp[i] = 0U;
    }

    for (i = 0U; i < cfg_pwm_ch_cnt; i++)
    {
        const hal_pwm_ch_cfg_t *c = &cfg_pwm_ch[i];
        uint32_t p;
        uint8_t  bit;

        if ((c->instance >= HAL_PWM_INST_MAX) ||
            (c->channel >= HAL_PWM_CH_MAX) ||
            (c->pad >= HAL_PWM_PAD_MAX))
        {
            return HAL_ERR_PARAM;
        }
        if (c->duty_init > HAL_PWM_PERMIL_MAX)
        {
            return HAL_ERR_PWM_DUTY_INVALID;
        }
        if ((c->freq_hz == 0U) || (!freq_to_period(c->freq_hz, &p)))
        {
            return HAL_ERR_PWM_FREQ_INVALID;
        }
        if ((freq_tmp[c->instance] != 0U) &&
            (freq_tmp[c->instance] != c->freq_hz))
        {
            return HAL_ERR_PWM_FREQ_INVALID;   /* 同实例异频: PRD 实例级, cfg 编表错误 */
        }

        bit = (uint8_t)(1U << c->channel);
        if ((mask_tmp[c->instance] & bit) != 0U)
        {
            return HAL_ERR_PARAM;              /* 同实例同通道重复 */
        }
        if (pad_owner[c->pad] != 0xFFU)
        {
            return HAL_ERR_PARAM;              /* pad 已被别的通道占用 */
        }

        freq_tmp[c->instance] = c->freq_hz;
        mask_tmp[c->instance] |= bit;
        pad_owner[c->pad]     = i;
    }

    return HAL_OK;
}

/**
 * @brief 初始化全部 PWM 通道
 * @return @ref hal_status_t, 错误码见 hal_pwm.h
 */
hal_status_t hal_pwm_init(void)
{
    hal_status_t rc;
    uint8_t i;
    uint32_t freq_tmp[HAL_PWM_INST_MAX];
    uint8_t  mask_tmp[HAL_PWM_INST_MAX];

    if (s_inited)
    {
        return HAL_OK;   /* 幂等 */
    }
    if (cfg_pwm_ch_cnt == 0U)
    {
        return HAL_OK;   /* 空表: 本板未用 PWM, 视为成功 */
    }
    if (cfg_pwm_ch_cnt > HAL_PWM_CH_CFG_MAX)
    {
        return HAL_ERR_PARAM;
    }

    /* APB 频率 = period 换算基准(官方例程同源 CLOCKDRV_APB) */
    if ((hal_clock_get_freq(HAL_CLOCK_APB, &s_apb_hz) != HAL_OK) ||
        (s_apb_hz == 0U))
    {
        return HAL_ERR_NOT_INIT;
    }

    /* 1) 全表预检(纯计算, 不碰硬件) —— 非法表在这里就返回, 硬件保持原样 */
    rc = pwm_table_precheck(freq_tmp, mask_tmp);
    if (rc != HAL_OK)
    {
        return rc;
    }
    for (i = 0U; i < HAL_PWM_INST_MAX; i++)
    {
        s_freq[i]    = freq_tmp[i];
        s_ch_mask[i] = mask_tmp[i];
    }

    /* 2) 绑定全部实例(PwmLiteDrv_Init 会复位 pad 路由, 必须在 ch_cfg 前) */
    rc = hal_pwm_cvm014x_init();
    if (rc != HAL_OK)
    {
        return rc;
    }

    /* 3) 时钟使能 + 模块配置(sync 模式, 写入缓冲至周期边界) */
    for (i = 0U; i < HAL_PWM_INST_MAX; i++)
    {
        if (s_ch_mask[i] == 0U)
        {
            continue;
        }
        if (hal_clock_enable((hal_clock_name_t)(HAL_CLOCK_PWMLITE0 + i), NULL)
            != HAL_OK)
        {
            return HAL_ERR_HARDWARE;
        }
        (void)freq_to_period(s_freq[i], &s_period[i]);
        hal_pwm_cvm014x_module_cfg(i, s_period[i]);
    }

    /* 4) 通道配置(pad 路由 + 阈值行为 + 初始占空比) */
    for (i = 0U; i < cfg_pwm_ch_cnt; i++)
    {
        const hal_pwm_ch_cfg_t *c = &cfg_pwm_ch[i];

        hal_pwm_cvm014x_ch_cfg(c->instance, c->channel, c->pad,
                               c->duty_init, s_period[c->instance]);
        s_duty[i] = c->duty_init;
    }

    /* 5) 使能模块 + 触发一次 sync, 冲刷初始化阶段的全部缓冲写入 */
    for (i = 0U; i < HAL_PWM_INST_MAX; i++)
    {
        if (s_ch_mask[i] != 0U)
        {
            hal_pwm_cvm014x_enable(i);
            hal_pwm_cvm014x_sync_trig(i);
        }
    }

    s_inited = true;
    return HAL_OK;
}

/** @brief 设置占空比(通道级, shadow 更新) */
hal_status_t hal_pwm_set_duty(uint8_t ch_id, uint16_t permil)
{
    const hal_pwm_ch_cfg_t *c;

    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }
    if (ch_id >= cfg_pwm_ch_cnt)
    {
        return HAL_ERR_PARAM;
    }
    if (permil > HAL_PWM_PERMIL_MAX)
    {
        return HAL_ERR_PWM_DUTY_INVALID;
    }

    c = &cfg_pwm_ch[ch_id];
    /* 写缓冲 + 触发: 下个周期边界生效, 不产生毛刺 */
    hal_pwm_cvm014x_duty_write(c->instance, c->channel, permil,
                               s_period[c->instance]);
    hal_pwm_cvm014x_sync_trig(c->instance);
    s_duty[ch_id] = permil;

    return HAL_OK;
}

/** @brief 读回最近设定的占空比(纯查询) */
uint16_t hal_pwm_get_duty(uint8_t ch_id)
{
    if ((!s_inited) || (ch_id >= cfg_pwm_ch_cnt))
    {
        return 0U;
    }
    return s_duty[ch_id];
}

/** @brief 动态改频(实例级作用域, 同实例占空比比例保持) */
hal_status_t hal_pwm_set_freq(uint8_t ch_id, uint32_t freq_hz)
{
    const hal_pwm_ch_cfg_t *c;
    uint32_t period;
    uint8_t i;

    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }
    if (ch_id >= cfg_pwm_ch_cnt)
    {
        return HAL_ERR_PARAM;
    }
    if ((freq_hz == 0U) || (!freq_to_period(freq_hz, &period)))
    {
        return HAL_ERR_PWM_FREQ_INVALID;
    }

    c = &cfg_pwm_ch[ch_id];

    /* 1) 写新周期(实例级缓冲) */
    hal_pwm_cvm014x_prd_write(c->instance, period);

    /* 2) 同实例全部通道按新 period 重算阈值, 占空比比例不变 */
    for (i = 0U; i < cfg_pwm_ch_cnt; i++)
    {
        if (cfg_pwm_ch[i].instance == c->instance)
        {
            hal_pwm_cvm014x_duty_write(c->instance, cfg_pwm_ch[i].channel,
                                       s_duty[i], period);
        }
    }

    /* 3) 一次触发, PRD + 全部 THR 在同一周期边界统一生效 */
    hal_pwm_cvm014x_sync_trig(c->instance);

    s_period[c->instance] = period;
    s_freq[c->instance]   = freq_hz;

    return HAL_OK;
}

/** @brief 查询通道当前频率(实例级, 只读) */
hal_status_t hal_pwm_get_freq(uint8_t ch_id, uint32_t *freq_hz)
{
    if ((freq_hz == NULL) || (ch_id >= cfg_pwm_ch_cnt))
    {
        return HAL_ERR_PARAM;
    }
    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }
    *freq_hz = s_freq[cfg_pwm_ch[ch_id].instance];
    return HAL_OK;
}

/** @brief 读实例 period 寄存器原始值(调试/验收对照) */
hal_status_t hal_pwm_get_period(uint8_t ch_id, uint32_t *period)
{
    if ((period == NULL) || (ch_id >= cfg_pwm_ch_cnt))
    {
        return HAL_ERR_PARAM;
    }
    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }
    return hal_pwm_cvm014x_prd_get(cfg_pwm_ch[ch_id].instance, period);
}

/** @brief 读通道阈值寄存器原始值(调试/验收对照) */
hal_status_t hal_pwm_get_threshold(uint8_t ch_id, uint32_t *thr0, uint32_t *thr1)
{
    uint32_t     v0 = 0U;
    uint32_t     v1 = 0U;
    hal_status_t rc;

    if ((ch_id >= cfg_pwm_ch_cnt) || ((thr0 == NULL) && (thr1 == NULL)))
    {
        return HAL_ERR_PARAM;
    }
    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }

    rc = hal_pwm_cvm014x_thr_get(cfg_pwm_ch[ch_id].instance,
                                 cfg_pwm_ch[ch_id].channel, &v0, &v1);
    if (rc == HAL_OK)
    {
        if (thr0 != NULL)
        {
            *thr0 = v0;
        }
        if (thr1 != NULL)
        {
            *thr1 = v1;
        }
    }
    return rc;
}
