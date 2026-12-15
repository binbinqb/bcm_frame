/**
 * @file    hal_irq_cvm014x.c
 * @brief   中断管理 HAL — CVM014x 平台实现
 * @author  binbina
 * @version 1.0.3
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次修正临界区：进入时只增强屏蔽（不再无条件写 0x50）、先设屏蔽再动共享状态、退出按层恢复，超容量时不写 BASEPRI（返修 R2） |
 * | V1.0.2 | 2026-10-26 | binbina | 补齐 BASEPRI 屏蔽切换同步屏障，明确调用上下文约束 |
 * | V1.0.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_irq.h"
#include "periph/cfg_irq.h"
#include "drivers/cpu/irq/irq_drv.h"
#include "drivers/cpu/cva/CVM014x.h"

#if (__NVIC_PRIO_BITS != 4U)
#error "本文件按 __NVIC_PRIO_BITS = 4 推导优先级编码与 BASEPRI 阈值（上板实测: 向 IPR 写 0xFF 回读 0xF0）。厂商头变更后须重新核算这两处。"
#endif

/** @brief 优先级分组: 4 位全抢占 + 0 位子优先（AIRCR PRIGROUP 字段值 = 3） */
#define HAL_IRQ_PRIO_GROUP   (3U)

/**
 * @brief SysTick 优先级 = 最低（15）（与 cfg_irq.c 表同口径的 PREEMPT 值）
 * @note 由 PRIGROUP = 3 ⇒ 配置值即硬件 level, 无需换算。
 */
#define HAL_IRQ_SYSTICK_PREEMPT  (15U)

/**
 * @brief 临界区屏蔽阈值 —— 「能否调用 RTOS API」的分界线
 * @warning 阈值必须 ≥ 1 —— 写 0 等于完全不屏蔽, 临界区形同虚设。
 */
/* HAL_IRQ_CRIT_PREEMPT 定义在 hal_irq.h（公共契约，OsIf 要与 FreeRTOS 核对） */
#define HAL_IRQ_CRIT_THRESHOLD   ((uint32_t)HAL_IRQ_CRIT_PREEMPT << (8U - (uint32_t)__NVIC_PRIO_BITS))

/**
 * @brief hal_irq_id_t → IRQn_Type 映射表
 * @note 下标 = hal_irq_id_t 枚举值, 严格对齐; 顺序变更须同步 hal_irq.h 枚举与 cfg_irq.c 表。
 */
static const IRQn_Type s_irq_id_map[] = {
    CAN0_ORed_0_15_MB_IRQn,  /* HAL_IRQ_CAN0_MB0_15 */
    CAN0_ORed_IRQn,          /* HAL_IRQ_CAN0_BUS */
    CAN1_ORed_0_15_MB_IRQn,  /* HAL_IRQ_CAN1_MB0_15 */
    CAN1_ORed_IRQn,          /* HAL_IRQ_CAN1_BUS */
    CAN2_ORed_0_15_MB_IRQn,  /* HAL_IRQ_CAN2_MB0_15 */
    CAN2_ORed_IRQn,          /* HAL_IRQ_CAN2_BUS */
    CAN3_ORed_0_15_MB_IRQn,  /* HAL_IRQ_CAN3_MB0_15 */
    CAN3_ORed_IRQn,          /* HAL_IRQ_CAN3_BUS */
    ADC0_IRQn,               /* HAL_IRQ_ADC0 */
    ADC1_IRQn,               /* HAL_IRQ_ADC1 */
    CMU_Pll_IRQn,            /* HAL_IRQ_CMU_PLL */
    CMU_Firc_IRQn,           /* HAL_IRQ_CMU_FIRC */
    CMU_Sosc_IRQn,           /* HAL_IRQ_CMU_SOSC */
    PDB0_IRQn,               /* HAL_IRQ_PDB0 */
    PDB1_IRQn,               /* HAL_IRQ_PDB1 */
    UART0_RxTx_IRQn,         /* HAL_IRQ_UART0_RXTX */
    UART1_RxTx_IRQn,         /* HAL_IRQ_UART1_RXTX */
    UART2_RxTx_IRQn,         /* HAL_IRQ_UART2_RXTX */
    UART3_RxTx_IRQn,         /* HAL_IRQ_UART3_RXTX */
    CAN0_Error_IRQn,
    CAN1_Error_IRQn,
    CAN2_Error_IRQn,
    PORTA_IRQn,              /* HAL_IRQ_PORTA (P4：休眠唤醒的引脚中断) */
};

static volatile uint32_t s_critical_depth;               /**< 临界区嵌套深度 */
static uint32_t          s_saved_baspri[HAL_IRQ_CRIT_MAX_NEST]; /**< 各层进入前的 BASEPRI */
static bool              s_inited;                       /**< 初始化完成标志 */

/** @brief 初始化: 优先级分组 + SysTick 优先级 + 应用 cfg_irq 表(接口见 hal_irq.h) */
void hal_irq_init(void)
{
    uint32_t             i;

    if (s_inited) {
        return;                     /* 幂等 */
    }

    /* 优先级分组: 4 位全抢占 + 0 位子优先（配置值 ≡ 硬件 level） */
    IrqDrv_SetPriorityGrouping(HAL_IRQ_PRIO_GROUP);

    /* SysTick 为负数 IRQn, 走 CMSIS 系统异常优先级寄存器; */
    NVIC_SetPriority(SysTick_IRQn, HAL_IRQ_SYSTICK_PREEMPT);

    /* 按配置表设置各外设中断优先级（不使能, 使能仍由外设 init 负责） */
    for (i = 0U; i < CFG_IRQ_TABLE_COUNT; i++) {
        IrqDrv_SetPriority((uint16_t)s_irq_id_map[cfg_irq_table[i].id],
                           (uint32_t)cfg_irq_table[i].preempt, 0U);
    }

    s_inited = true;
}

/**
 * @brief 进入临界区: 抬 BASEPRI 至屏蔽阈值 + 嵌套计数(接口见 hal_irq.h)
 * @details 先保持或增强原 BASEPRI 并完成同步，再保存状态及修改嵌套深度。
 */
void hal_irq_critical_enter(void)
{
    uint32_t prev = __get_BASEPRI();
    uint32_t mask = prev;

    if ((prev == 0U) || (prev > HAL_IRQ_CRIT_THRESHOLD)) {
        mask = HAL_IRQ_CRIT_THRESHOLD;
    }
    __set_BASEPRI(mask);
    __DSB();
    __ISB();

    /* 先设屏蔽、再动共享状态：置屏蔽后优先级 5~15 的中断进不来， */
    if (s_critical_depth < HAL_IRQ_CRIT_MAX_NEST) {
        s_saved_baspri[s_critical_depth] = prev;   /* 存"进入前"的真实值 */
    }
    s_critical_depth++;
}

/**
 * @brief 退出临界区: 嵌套计数归零才放开全部中断(接口见 hal_irq.h)
 * @note 与 @ref hal_irq_critical_enter 配对; depth 已为 0 时重复调用静默无害, 用于防御非配对调用（不静默放开是更坏的结果）。
 */
void hal_irq_critical_exit(void)
{
    if (s_critical_depth == 0U) {
        return;                          /* 非配对调用: 静默无害, 绝不放开外层屏蔽 */
    }

    s_critical_depth--;

    if (s_critical_depth < HAL_IRQ_CRIT_MAX_NEST) {
        /* 恢复到**进入这一层之前**的值（可能是 0，也可能是外层的更强屏蔽） */
        __DMB();
        __set_BASEPRI(s_saved_baspri[s_critical_depth]);
        __ISB();
    }
}

/** @brief 使能指定中断(薄转发, 接口见 hal_irq.h) */
void hal_irq_enable(uint16_t irqn)
{
    IrqDrv_EnableIrq(irqn);
}

/** @brief 禁能指定中断(薄转发, 接口见 hal_irq.h) */
void hal_irq_disable(uint16_t irqn)
{
    IrqDrv_DisableIrq(irqn);
}

/** @brief 清除指定中断挂起标志(薄转发, 接口见 hal_irq.h) */
void hal_irq_clear_pending(uint16_t irqn)
{
    IrqDrv_ClearPending(irqn);
}

/**
 * @brief 查 ID → IRQn（越界返回 false）
 * @param [in] id cfg 中断 ID
 * @param [out] out 命中的 IRQn
 */
static bool irq_id_lookup(hal_irq_id_t id, uint16_t *out)
{
    if (((uint32_t)id >= (uint32_t)HAL_IRQ_ID_NUM) || (out == NULL)) {
        return false;
    }
    *out = (uint16_t)s_irq_id_map[id];
    return true;
}

/** @brief 按 ID 使能中断(接口见 hal_irq.h) */
void hal_irq_enable_id(hal_irq_id_t id)
{
    uint16_t irqn;

    if (irq_id_lookup(id, &irqn)) {
        IrqDrv_EnableIrq(irqn);
    }
}

/** @brief 按 ID 禁能中断(接口见 hal_irq.h) */
void hal_irq_disable_id(hal_irq_id_t id)
{
    uint16_t irqn;

    if (irq_id_lookup(id, &irqn)) {
        IrqDrv_DisableIrq(irqn);
    }
}

/** @brief 按 ID 清除挂起标志(接口见 hal_irq.h) */
void hal_irq_clear_pending_id(hal_irq_id_t id)
{
    uint16_t irqn;

    if (irq_id_lookup(id, &irqn)) {
        IrqDrv_ClearPending(irqn);
    }
}

/* 低功耗：整体静默 / 恢复 */

/** @brief NVIC 使能寄存器字数（Cortex-M4: ISER[0..7] 覆盖 240 个外部中断） */
#define HAL_IRQ_NVIC_WORDS   (8U)

/** @brief 中断使能快照（hal_irq_suspend_all_except 保存、hal_irq_restore_all 还回） */
static uint32_t s_iser_snapshot[HAL_IRQ_NVIC_WORDS];
/** @brief 是否处于"整体静默"态（兼作嵌套保护：重复 suspend 不覆盖快照） */
static bool     s_all_suspended;

/** @brief 整体静默除 keep 外的全部中断(接口与理由见 hal_irq.h) */
void hal_irq_suspend_all_except(hal_irq_id_t keep)
{
    uint16_t keep_irqn = 0U;
    uint32_t n;

    if (s_all_suspended) {
        return;                     /* 已在挂起态: 不覆盖快照（否则恢复会把中断全关） */
    }

    for (n = 0U; n < HAL_IRQ_NVIC_WORDS; n++)
    {
        s_iser_snapshot[n] = NVIC->ISER[n];   /* ISER 可读回当前使能位 */
        NVIC->ICER[n]      = 0xFFFFFFFFUL;    /* 全关 */
        NVIC->ICPR[n]      = 0xFFFFFFFFUL;    /* ★ 清挂起: 少了这一步 __WFI 会立刻返回 */
    }

    if (irq_id_lookup(keep, &keep_irqn))
    {
        NVIC->ISER[(uint32_t)keep_irqn >> 5] = 1UL << ((uint32_t)keep_irqn & 0x1FUL);
    }

    s_all_suspended = true;
}

/** @brief 恢复整体静默前的中断使能状态(接口见 hal_irq.h) */
void hal_irq_restore_all(void)
{
    uint32_t n;

    if (!s_all_suspended) {
        return;
    }

    for (n = 0U; n < HAL_IRQ_NVIC_WORDS; n++)
    {
        NVIC->ISER[n] = s_iser_snapshot[n];
        NVIC->ICER[n] = (uint32_t)(~s_iser_snapshot[n]);   /* ICER 写 1 才清，需取反 */
    }

    s_all_suspended = false;
}
