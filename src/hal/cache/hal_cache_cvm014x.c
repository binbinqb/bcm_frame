/**
 * @file    hal_cache_cvm014x.c
 * @brief   CVM014x flash 加速 cache 平台实现(适配层)
 * @author  binbina
 * @version 1.0.1
 * @ingroup hal_cache
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stddef.h>

#include "hal_cache.h"
#include "hal_systick.h"    /**< hal_systick_cycles: 耗时法测量的周期来源(DWT CYCCNT) */

/* SDK 头 —— 本模块唯一 include SDK 的位置 */
#include "drivers/cpu/cva/CVM014x.h"    /**< CACHE_BASE / CACHE / CacheRegType */
#include "reg/cache_reg.h"              /**< CACHE_CTRL_* 位定义与 CacheReg_* 原语 */

/* 私有常量与状态 */

/** @brief cache 推荐工作配置 */
#define HAL_CACHE_CTRL_WORKING                                          \
    (CACHE_CTRL_EN_MASK      | CACHE_CTRL_FLS_EN_MASK  |                \
     CACHE_CTRL_PFB_EN_MASK  | CACHE_CTRL_HCNT_EN_MASK |                \
     CACHE_CTRL_MCNT_EN_MASK | CACHE_CTRL_R0_MODE_MASK)

/** @brief 回读校验用的"粘滞位"掩码 */
#define HAL_CACHE_CTRL_STICKY_MASK                                      \
    (HAL_CACHE_CTRL_WORKING & ~(uint32_t)CACHE_CTRL_FLS_EN_MASK)

/**
 * @brief 未命中计数器寄存器地址(`MCNT`, 结构体偏移 0x10)
 * @details 结构体里 HCNT/MCNT 声明为 `const volatile`(只读语义), 成员不可赋值, 故写操作按裸地址进行。
 */
#define CACHE_MCNT_ADDR     (CACHE_BASE + 0x10UL)

/**
 * @brief 命中计数器寄存器地址(`HCNT`, 结构体偏移 0x14)
 * @see CACHE_MCNT_ADDR 的重要说明(只读、不可清零)
 */
#define CACHE_HCNT_ADDR     (CACHE_BASE + 0x14UL)

/**
 * 模块初始化完成标志(保证 init 幂等, 且不覆盖调用方的后续改动)
 */
static bool s_inited = false;

/* 内部辅助 */

/**
 * @brief 写 CTRL 并回读校验(只校验掩码内的位, 容忍保留位回读差异)
 * @param [in] mask 需要置 1 的位掩码
 * @return HAL_OK 校验通过; HAL_ERR_HARDWARE 未生效
 */
static hal_status_t ctrl_write_checked(uint32_t mask)
{
    uint32_t rd;

    CACHE->CTRL = mask;
    __DSB();    /* 确保写入在随后回读前到达外设 */

    rd = CACHE->CTRL;
    return ((rd & mask) == mask) ? HAL_OK : HAL_ERR_HARDWARE;
}

/* 公共 API 实现 */

hal_status_t hal_cache_init(void)
{
    if (s_inited) {
        return HAL_OK;   /* 幂等: 不覆盖调用方通过 region_set / disable 做的改动 */
    }

    if (ctrl_write_checked(HAL_CACHE_CTRL_WORKING) != HAL_OK) {
        return HAL_ERR_HARDWARE;
    }

    s_inited = true;
    return HAL_OK;
}

hal_status_t hal_cache_enable(void)
{
    return ctrl_write_checked(HAL_CACHE_CTRL_WORKING);
}

hal_status_t hal_cache_disable(void)
{
    CACHE->CTRL = 0U;
    __DSB();
    return HAL_OK;
}

bool hal_cache_is_enabled(void)
{
    return (CacheReg_GetCtrlEn(CACHE) == 1U);
}

hal_status_t hal_cache_region_set(bool r0_cacheable, bool r2_cacheable)
{
    uint8_t r0 = (r0_cacheable == true) ? 1U : 0U;
    uint8_t r2 = (r2_cacheable == true) ? 1U : 0U;

    if (CacheReg_GetCtrlEn(CACHE) == 0U) {
        return HAL_ERR_NOT_READY;   /* 旁路状态下 region 位无意义 */
    }

    CacheReg_SetCtrlR0Mode(CACHE, r0);
    CacheReg_SetCtrlR2Mode(CACHE, r2);
    __DSB();

    /* 回读确认(位域原语是 RMW, 每次重读 CTRL, 可能互相覆盖 —— 校验是唯一保障) */
    if ((CacheReg_GetCtrlR0Mode(CACHE) != r0) ||
        (CacheReg_GetCtrlR2Mode(CACHE) != r2)) {
        return HAL_ERR_HARDWARE;
    }
    return HAL_OK;
}

hal_status_t hal_cache_flush(hal_cache_flush_mode_t mode)
{
    uint32_t ctrl;

    if (CacheReg_GetCtrlEn(CACHE) == 0U) {
        return HAL_ERR_NOT_READY;   /* 已旁路: 无行可失效 */
    }

    ctrl = CACHE->CTRL;

    switch (mode) {
    case HAL_CACHE_FLUSH_BY_EN_TOGGLE:

        CACHE->CTRL = ctrl & ~CACHE_CTRL_EN_MASK;
        __DSB();
        CACHE->CTRL = ctrl;
        __DSB();
        break;

    case HAL_CACHE_FLUSH_BY_FLS_PULSE:

        CACHE->CTRL = ctrl | CACHE_CTRL_FLS_EN_MASK;
        __DSB();
        /* 此处不再回写 ctrl: 该位已被硬件清除, 回写反而会再触发一次 */
        break;

    default:
        return HAL_ERR_PARAM;
    }

    return HAL_OK;
}

uint32_t hal_cache_ctrl_raw(void)
{
    return CACHE->CTRL;
}

uint32_t hal_cache_hit_count(void)
{
    return CacheReg_GetHCntHitCnt(CACHE);
}

uint32_t hal_cache_miss_count(void)
{
    return CacheReg_GetMCntMissCnt(CACHE);
}

void hal_cache_counter_reset(void)
{
    (*(volatile uint32_t *)(uintptr_t)CACHE_HCNT_ADDR) = 0U;
    (*(volatile uint32_t *)(uintptr_t)CACHE_MCNT_ADDR) = 0U;
    __DSB();
}

hal_status_t hal_cache_probe(uint32_t addr, uint32_t repeat,
                             uint32_t *cycles, uint32_t *hit, uint32_t *miss)
{
    const volatile uint32_t *p;
    uint32_t i;
    uint32_t sink;
    uint32_t cyc0;

    if (((addr & 0x3UL) != 0UL) || (repeat == 0U) ||
        (cycles == NULL) || (hit == NULL) || (miss == NULL)) {
        return HAL_ERR_PARAM;
    }

    p = (const volatile uint32_t *)(uintptr_t)addr;

    /* 预热一次: 该地址可能已因取指/前次访问入 cache, 先读一次使状态稳定 */
    sink = p[0];
    (void)sink;

    cyc0 = hal_systick_cycles();

    /* 连续读同一地址 —— volatile 保证每次访问真实发生, 不被编译器合并/删除 */
    for (i = 0U; i < repeat; i++) {
        sink ^= p[0];
    }
    (void)sink;     /* 结果不使用, 目的只是"让每次读有消费者" */

    *cycles = hal_systick_cycles() - cyc0;
    *hit    = hal_cache_hit_count();
    *miss   = hal_cache_miss_count();
    return HAL_OK;
}
