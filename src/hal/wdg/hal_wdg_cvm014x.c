/**
 * @file    hal_wdg_cvm014x.c
 * @brief   看门狗管理 HAL — CVM014x 平台实现
 * 职责:
 * - 遍历 cfg_wdg 表, 按类型(init/enable/refresh)分派
 * - INTERNAL: WdgDrv_Configure(256 预分频, TOVAL 16 位) + Enable + Refresh + 回读校验
 * - GPIO:     hal_dio_toggle(喂狗脚)
 * - SPI:      未实现，配置/喂狗均如实返回 HAL_ERR_NOT_SUPPORTED
 * 时基: hal_systick 1ms(hal_wdg_task 按 feed_ms 差值判断喂狗时机)
 * 本文件是 Src/hal/ 目录下唯一允许 include wdg_drv.h 的文件。
 * 遵守 MISRA C:2012 Required 规则。
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，删除未实现的 SPI 喂狗桩函数并修正函数定义换行 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stddef.h>
#include "hal_wdg.h"
#include "hal_systick.h"
#include "hal_port.h"
#include "hal_dio.h"
#include "periph/cfg_wdg.h"

#include "drivers/wdg/wdg_drv.h"   /* 唯一 include SDK WDG driver */
#include "drivers/cpu/cva/CVM014x.h"   /* WDG 外设实例宏(寄存器基址) */

/* ! SDK WDG 驱动句柄 — 本模块自持, 不再借用 main 的 McuType 全局实例。 */
static WdgDrvType s_wdg_handle;

/* ! 运行期状态(每路一个) */
typedef struct {
    bool     enabled;       /*!< 是否已启动                */
    /** @brief 该路是否具备喂狗能力（1=可喂；0=配置失败/类型未实现） */
    bool     usable;
    uint32_t last_feed_ms;  /*!< 上次喂狗时间戳(ms)        */
    uint32_t feed_count;    /*!< 喂狗**成功**次数(诊断用)  */
    uint32_t feed_try;      /*!< 喂狗**尝试**次数(诊断用)  */
    uint32_t refresh_fail;  /*!< 喂狗失败次数(诊断用)      */
    uint32_t toval;         /*!< INTERNAL: 回读的 TOVAL(诊断 16 位截断) */
    bool     cfg_ok;        /*!< INTERNAL: 配置回读校验通过            */
} hal_wdg_runtime_t;

/** @brief 运行期状态表容量 = `s_rt[]` 长度。 */
#define HAL_WDG_RT_MAX     8U

static hal_wdg_runtime_t s_rt[HAL_WDG_RT_MAX];  /* 最多 8 路, 足够 */
static bool              s_hold[HAL_WDG_RT_MAX];
static bool              s_inited;

/** @brief 预分频后 1 tick 的毫秒数: LPO128K / 256 = 500Hz → 1 tick = 2ms */
#define WDG_TICK_MS        2U
/** @brief TOVAL 寄存器有效位宽上限(16 位, 见 wdg_reg.h 的 TOVAL_HIGH/LOW 掩码) */
#define WDG_TOVAL_MAX      0xFFFFU

static uint32_t wdg_ms_to_ticks(uint32_t ms)
{
    uint32_t ticks = ms / WDG_TICK_MS;

    if (ticks == 0U) {
        ticks = 1U;                 /* 输入过小, 保底 1 tick(2ms)   */
    }
    if (ticks > WDG_TOVAL_MAX) {
        ticks = WDG_TOVAL_MAX;      /* 钳到 16 位上限, 宁长勿短     */
    }
    return ticks;
}

static void wdg_internal_init(const hal_wdg_cfg_t *cfg, uint8_t idx)
{
    WdgDrv_ConfigureType wdg_cfg;

    /* 先刷新一次(配置前需 WDG 处于已知状态) */
    WdgDrv_Refresh(&s_wdg_handle);

    WdgDrv_GetDefaultConfig(&wdg_cfg);
    wdg_cfg.clkSource       = WDGDRV_CLK_SRC_LPO128K;  /* 独立低功耗时钟 */
    wdg_cfg.winEnable       = (uint8_t)(cfg->window_en ? 1U : 0U);
    wdg_cfg.prescalerEnable = 1U;                       /* 256 分频: TOVAL 16 位, 必须开 */
    wdg_cfg.enable          = 0U;                       /* 先不使能, enable 阶段再开 */
    wdg_cfg.intEnable       = 0U;                       /* 暂不开溢出前中断 */
    wdg_cfg.updateEnable    = 1U;                       /* 允许后续更新   */
    wdg_cfg.stopModeEnable  = 0U;                       /* Stop 模式不运行 */
    wdg_cfg.timeoutValue    = wdg_ms_to_ticks(cfg->timeout_ms);
    if (cfg->window_en) {
        /* 窗口值: 超时的 50%, 喂狗不得早于此值 */
        wdg_cfg.windowValue = wdg_ms_to_ticks(cfg->timeout_ms) / 2U;
    } else {
        wdg_cfg.windowValue = 0U;
    }

    WdgDrv_Configure(&s_wdg_handle, &wdg_cfg);

    {
        WdgDrv_ConfigureType now;

        WdgDrv_GetCurrentConfig(&s_wdg_handle, &now);
        s_rt[idx].toval  = now.timeoutValue;
        s_rt[idx].cfg_ok = ((now.timeoutValue == wdg_cfg.timeoutValue) &&
                            (now.prescalerEnable != 0U));
    }
}

static void wdg_internal_enable(void)
{
    WdgDrv_Enable(&s_wdg_handle);
}

static void wdg_internal_disable(void)
{
    WdgDrv_Disable(&s_wdg_handle);
}

/**
 * @brief 上报一次致命喂狗失败（P2 故障落点）
 * @details 喂狗失败意味着设备即将被复位而无人知晓，属不可恢复类， 必须走 @ref HAL_ERROR_HANDLER（应用层据此进安全态/记 DTC）。
 * @param [in] idx 该路在 cfg 表中的下标（作为错误上下文的 instance）
 */
static void wdg_report_refresh_fail(uint8_t idx)
{
    hal_err_t err;

    err.code     = HAL_ERR_WDG_REFRESH_FAIL;
    err.instance = idx;
    err.extra    = 0U;
    HAL_ERROR_HANDLER(HAL_ERR_WDG_REFRESH_FAIL, err);
}

/**
 * @brief 喂一次内置 WDG, 并回读确认真的生效
 * @param [in] idx 该路在 cfg 表中的下标
 * @retval HAL_OK 喂狗有效
 * @retval HAL_ERR_WDG_REFRESH_FAIL 喂狗无效（EN 位丢失或配置未生效）
 */
static hal_status_t wdg_refresh_internal(uint8_t idx)
{
    WdgDrv_ConfigureType now;

    WdgDrv_Refresh(&s_wdg_handle);
    WdgDrv_GetCurrentConfig(&s_wdg_handle, &now);

    if ((now.enable == 0U) || (!s_rt[idx].cfg_ok)) {
        s_rt[idx].refresh_fail++;
        wdg_report_refresh_fail(idx);
        return HAL_ERR_WDG_REFRESH_FAIL;
    }
    return HAL_OK;
}

/** @brief 将数字喂狗脚访问失败交给既有错误落点，不吞掉 Dio 返回值。 */
static void wdg_dio_report(hal_status_t status, uint8_t index)
{
    if (status != HAL_OK) {
        hal_err_t error;

        error.code = HAL_ERR_WDG_REFRESH_FAIL;
        error.instance = index;
        error.extra = (uint16_t)status;
        HAL_ERROR_HANDLER(HAL_ERR_WDG_REFRESH_FAIL, error);
    }
}

/**
 * @brief 初始化外部看门狗喂狗脚（启动时提交物理低电平）
 * @param [in] cfg 该路配置（Port 必须已完成配置）
 * @param [in] index cfg 表下标（错误上下文）
 */
static hal_status_t wdg_gpio_init(const hal_wdg_cfg_t *cfg, uint8_t index)
{
    hal_status_t st = hal_dio_write(cfg->gpio_pin, false);

    wdg_dio_report(st, index);
    return st;
}

/**
 * @brief 翻转一次喂狗脚电平
 * @return Dio 访问状态；失败表示本周期没喂成，调用方不得计入成功次数。
 */
static hal_status_t wdg_gpio_refresh(const hal_wdg_cfg_t *cfg, uint8_t index)
{
    hal_status_t st = hal_dio_toggle(cfg->gpio_pin);

    wdg_dio_report(st, index);
    return st;
}

/**
 * @brief 运行期可跟踪的路数 = min(cfg 表项数, s_rt[] 容量)
 * @details 所有 `s_rt[]` 的循环与下标校验都必须用它，而不是直接用 `cfg_wdg_count` —— 后者若大于容量会越界。
 */
static uint8_t rt_cap(void)
{
    return (cfg_wdg_count > HAL_WDG_RT_MAX) ? HAL_WDG_RT_MAX : cfg_wdg_count;
}

hal_status_t hal_wdg_init(void)
{
    uint8_t      i;
    uint8_t      n;
    hal_status_t ret = HAL_OK;

    if (s_inited) {
        return HAL_OK;
    }

    /* cfg 表项数超过运行期容量会**越界写 s_rt[]** ⇒ 属配置错误（P0）： */
    HAL_ASSERT(cfg_wdg_count <= HAL_WDG_RT_MAX);
    n = rt_cap();

    /* SDK 句柄自绑定: boot/app 均无需再手动 WdgDrv_Init */
    WdgDrv_Init(&s_wdg_handle, WDG);

    for (i = 0U; i < n; i++) {
        const hal_wdg_cfg_t *cfg = &cfg_wdg_list[i];

        s_rt[i].enabled      = false;
        s_rt[i].usable       = false;
        s_rt[i].last_feed_ms = hal_systick_ms();
        s_rt[i].feed_count   = 0U;
        s_rt[i].feed_try     = 0U;
        s_rt[i].refresh_fail = 0U;
        s_hold[i]            = false;

        switch ((int)cfg->type) {
        case (int)HAL_WDG_TYPE_INTERNAL:
            if (cfg->enabled) {
                wdg_internal_init(cfg, i);
                if (!s_rt[i].cfg_ok) {
                    ret = HAL_ERR_HARDWARE;
                } else {
                    s_rt[i].usable = true;
                }
            } else {
                /* bring-up 调试期暂时关闭内部 WDG, 仅保留 GPIO 外部看门狗。 */
                wdg_internal_disable();
            }
            break;
        case (int)HAL_WDG_TYPE_GPIO:
            if (wdg_gpio_init(cfg, i) != HAL_OK) {
                ret = HAL_ERR_HARDWARE;   /* 喂狗脚访问失败 ⇒ 该路不可用 */
            } else {
                s_rt[i].usable = true;
            }
            break;
        case (int)HAL_WDG_TYPE_SPI:

            ret = HAL_ERR_NOT_SUPPORTED;
            break;
        default:
            /* 未知类型, 不初始化 */
            break;
        }
    }

    s_inited = true;
    return ret;
}

hal_status_t hal_wdg_enable(void)
{
    uint8_t      i;
    hal_status_t ret = HAL_OK;

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }

    for (i = 0U; i < rt_cap(); i++) {
        const hal_wdg_cfg_t *cfg = &cfg_wdg_list[i];

        if (!cfg->enabled) {
            continue;               /* cfg 标记不使能, 跳过 */
        }

        if (!s_rt[i].usable) {
            if (ret == HAL_OK) {
                ret = HAL_ERR_NOT_READY;
            }
            continue;
        }

        switch ((int)cfg->type) {
        case (int)HAL_WDG_TYPE_INTERNAL:
            wdg_internal_enable();
            break;
        case (int)HAL_WDG_TYPE_GPIO:
            /* 外部看门狗上电即运行, 无显式启动 */
            break;
        default:
            break;
        }

        s_rt[i].enabled = true;
    }

    return ret;
}

hal_status_t hal_wdg_start(void)
{
    hal_status_t ret = hal_wdg_init();      /* 遍历表初始化所有路 */
    hal_status_t en  = hal_wdg_enable();    /* 启动所有 enabled 的路 */

    /* init 失败优先返回(配置未生效比"未启用"更值得上报) */
    return (ret != HAL_OK) ? ret : en;
}

void hal_wdg_task(void)
{
    uint8_t i;

    if (!s_inited) {
        return;
    }

    for (i = 0U; i < rt_cap(); i++) {
        const hal_wdg_cfg_t  *cfg = &cfg_wdg_list[i];
        hal_wdg_runtime_t    *rt  = &s_rt[i];
        uint32_t              now;

        if (!rt->enabled) {
            continue;
        }

        now = hal_systick_ms();

        /* 按各自 feed_ms 判断是否到点 */
        if (!hal_systick_elapsed(rt->last_feed_ms, cfg->feed_ms)) {
            continue;
        }

        /* 到点, 喂狗 */

        if (s_hold[i]) {
            continue;
        }

        rt->feed_try++;

        switch ((int)cfg->type) {
        case (int)HAL_WDG_TYPE_INTERNAL:
            /* 失败已在 wdg_refresh_internal 内计数 + 走 HAL_ERROR_HANDLER 上报, */
            if (wdg_refresh_internal(i) == HAL_OK) {
                rt->feed_count++;
            }
            break;
        case (int)HAL_WDG_TYPE_GPIO:
            if (wdg_gpio_refresh(cfg, i) == HAL_OK) {
                rt->feed_count++;
            } else {
                rt->refresh_fail++;   /* 上报已在 wdg_dio_report 内完成 */
            }
            break;
        case (int)HAL_WDG_TYPE_SPI:
            /* usable=false 的路不可能进到这里；仍按失败处理, 不静默成功 */
            rt->refresh_fail++;
            break;
        default:
            break;
        }

        rt->last_feed_ms = now;
    }
}

hal_status_t hal_wdg_feed(uint8_t idx)
{
    const hal_wdg_cfg_t *cfg;

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (idx >= rt_cap()) {
        return HAL_ERR_PARAM;
    }

    cfg = &cfg_wdg_list[idx];

    if (!s_rt[idx].enabled) {
        /* cfg 标记不使能: 该路不在保护链里, 喂了也不算, 如实告知调用方 */
        return HAL_ERR_NOT_READY;
    }

    s_rt[idx].feed_try++;

    switch ((int)cfg->type) {
    case (int)HAL_WDG_TYPE_INTERNAL:
        if (wdg_refresh_internal(idx) != HAL_OK) {
            return HAL_ERR_WDG_REFRESH_FAIL;
        }
        break;
    case (int)HAL_WDG_TYPE_GPIO:
        if (wdg_gpio_refresh(cfg, idx) != HAL_OK) {
            s_rt[idx].refresh_fail++;
            return HAL_ERR_WDG_REFRESH_FAIL;
        }
        break;
    case (int)HAL_WDG_TYPE_SPI:
        /* SBC/SPI 喂狗是桩: 不能假装成功, 否则调用方以为狗已喂 */
        return HAL_ERR_NOT_SUPPORTED;
    default:
        return HAL_ERR_NOT_SUPPORTED;
    }

    s_rt[idx].feed_count++;
    return HAL_OK;
}

hal_status_t hal_wdg_arm(uint8_t idx)
{
    const hal_wdg_cfg_t *cfg;

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (idx >= rt_cap()) {
        return HAL_ERR_PARAM;
    }

    cfg = &cfg_wdg_list[idx];

    /* 外部 WDG(GPIO/SPI)上电即运行, 没有"武装"这个动作: */
    if (cfg->type != HAL_WDG_TYPE_INTERNAL) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    if (s_rt[idx].enabled) {
        return HAL_OK;              /* 幂等: 已启动不重复配置 */
    }

    /* 走与 hal_wdg_init 完全相同的配置路径（同一份 timeout_ms / 预分频）， */
    wdg_internal_init(cfg, idx);
    if (!s_rt[idx].cfg_ok) {
        /* 配置未写入 ⇒ **不 enable**：宁可"没有狗"，也不要"以为有狗其实没有" */
        return HAL_ERR_HARDWARE;
    }

    wdg_internal_enable();

    s_rt[idx].last_feed_ms = hal_systick_ms();
    s_rt[idx].enabled      = true;
    s_hold[idx]            = false;

    return HAL_OK;
}

hal_status_t hal_wdg_hold(uint8_t idx, bool hold)
{
    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (idx >= rt_cap()) {
        return HAL_ERR_PARAM;
    }

    s_hold[idx] = hold;
    return HAL_OK;
}

hal_status_t hal_wdg_get_diag(uint8_t idx, hal_wdg_diag_t *out)
{
    /* 边界用 rt_cap()：本函数访问 s_rt[]，超容量即越界 */
    if ((idx >= rt_cap()) || (out == NULL)) {
        return HAL_ERR_PARAM;
    }
    out->feed_count    = s_rt[idx].feed_count;
    out->feed_try      = s_rt[idx].feed_try;
    out->refresh_fail  = s_rt[idx].refresh_fail;
    out->last_feed_ms  = s_rt[idx].last_feed_ms;
    out->enabled       = s_rt[idx].enabled;
    /* cfg_ok 只对"**已启动的内置 WDG**"有意义：未启动的路根本没做配置回读， */
    out->cfg_ok        = ((cfg_wdg_list[idx].type == HAL_WDG_TYPE_INTERNAL) &&
                          s_rt[idx].enabled) ? s_rt[idx].cfg_ok : true;
    out->held          = s_hold[idx];
    return HAL_OK;
}

uint8_t hal_wdg_count(void)
{
    return cfg_wdg_count;
}

const hal_wdg_cfg_t *hal_wdg_get_cfg(uint8_t idx)
{
    if (idx >= cfg_wdg_count) {
        return NULL;
    }
    return &cfg_wdg_list[idx];
}

uint32_t hal_wdg_get_toval(uint8_t idx)
{
    if (idx >= rt_cap()) {          /* 访问 s_rt[] ⇒ 以容量为界 */
        return 0U;
    }
    return s_rt[idx].toval;
}

bool hal_wdg_is_cfg_ok(uint8_t idx)
{
    if (idx >= rt_cap()) {          /* 访问 s_rt[] ⇒ 以容量为界 */
        return false;
    }
    return s_rt[idx].cfg_ok;
}
