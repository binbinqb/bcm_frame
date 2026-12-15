/**
 * @file    cfg_irq.c
 * @brief   中断优先级配置表 — CVM014x
 *
 * @details 本芯片实现 4 位抢占优先级（**上板实测**：向任一 NVIC IPR 字节写 0xFF
 *          回读 0xF0 ⇒ 16 级，0~15，数值越小越紧急）。分组 PRIGROUP = 3
 *          （4 位全抢占 + 0 位子优先）⇒ **本表 PREEMPT 值 ≡ 硬件 IPR = 值<<4
 *          ≡ 硬件优先级 level**，三者一一对应、无缩放。
 *
 *          | PREEMPT | 类别              | 中断源                          | 穿透临界区 |
 *          |---------|-------------------|---------------------------------|-----------|
 *          | 0       | 安全类(不可延迟)  | CMU_PLL / CMU_FIRC / CMU_SOSC   | 是        |
 *          | 1       | 故障类            | CAN0~2_BUS / CAN0~2_ERR         | 是        |
 *          | 2       | 时间关键收帧      | CAN0/CAN1 MB0_15                | 是        |
 *          | 3       | 周期采样          | ADC0 / ADC1（暂走轮询）         | 是        |
 *          | 4       | 触发链 / 预留     | PDB0 / PDB1（ADC 已改软件触发） | 是        |
 *          | 5       | 可缓冲通信(预留)  | CAN2/CAN3 MB0_15                | 否        |
 *          | 6       | 低速 / 调试       | UART0~3_RXTX（shell 在内）、PORTA | 否      |
 *          | 15      | 时基 / RTOS 内核  | SysTick（PendSV 同档）          | 否        |
 *
 *          **临界区分界 = PREEMPT 5**：`hal_irq_critical_enter/exit` 用 BASEPRI
 *          屏蔽「level ≥ 5」的中断 ⇒ 以上 0~4 全部**穿透**。这条分界线同时就是
 *          「能否调用 FreeRTOS API」的边界（见 hal_irq.h 契约与
 *          FreeRTOSConfig.h 的 configMAX_SYSCALL_INTERRUPT_PRIORITY）。
 *
 * @section CFG_IRQ_TRIM 为什么本表不做实例裁剪
 *          WB-03 要求"关闭实例的专用资源消失"。本表**不属于**该范畴，理由是：
 *          - 表项是 **NVIC 优先级寄存器初值**，不是外设资源；寄存器在芯片里恒存在，
 *            写一条 IPR 与"使能中断"是两件事（使能仍由各驱动 init 负责）。
 *          - `hal_irq_id_t` 是**芯片级枚举**，`HAL_IRQ_ID_NUM` 固定 23；
 *            cfg_irq.c 的两条 `_Static_assert` 要求表项数与之精确相等 ——
 *            按实例裁剪会让"某条中断留在复位默认优先级 0（最高）"，
 *            反而**穿透临界区**（见 hal_types.h 的 B8a/P4 注释）。
 *          - 实例关闭后，其 ISR 源文件不编入 ⇒ 该中断永远不会被使能 ⇒
 *            这一行不产生任何运行期行为。
 *          ⇒ 结论：**整表恒编，实例级裁剪由源清单负责**。这条差异已写入
 *            WB-03/WB-06 交付报告的"与工作包预期的偏差"一节。
 *
 * @note    - 表项用平台无关 hal_irq_id_t，不出现 SDK 的 IRQn 枚举（架构铁律）；
 *          - ID → IRQn 的映射见 hal_irq_cvm014x.c；
 *          - **SysTick 不进本表**（负 IRQn，索引域不符）。其值由
 *            hal_irq_cvm014x.c 的 `HAL_IRQ_SYSTICK_PREEMPT` 持有，取 **15（最低）**
 *            —— `SysTick_Config()` 会强制写最低优先级，取 15 可消除"两处写、
 *            后者静默胜出"的次序依赖，同时提前对齐 FreeRTOS 的要求。
 *
 * @warning **迁移 FreeRTOS 时必须整体复核本优先级体系**：
 *          ① `configMAX_SYSCALL_INTERRUPT_PRIORITY` 必须与上表的 **5 分界精确对齐**；
 *          ② SysTick/PendSV 必须同处最低优先级 —— 当前 SysTick 已是 15，与之吻合。
 *
 * @author  binbina
 * @version 1.0.1
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：全芯片优先级元数据；初始化只设优先级，不使能设备 |
 * | V1.0.1 | 2026-10-29 | binbina | 表项改命名初始化：位置初始化在加字段时会静默错位（值落到类型不同的字段上，编译器不报错），命名初始化让漏填字段自动为 0、加字段不影响既有行 |
 *
 * @ingroup cfg_periph
 */

#include "periph/cfg_irq.h"

/** @brief 中断优先级配置表（表项数须与 @ref CFG_IRQ_TABLE_COUNT 一致） */
const hal_irq_cfg_t cfg_irq_table[] = {
    /* ── 优先级 0：安全类 —— 时钟失锁告警，系统跑飞级事件，绝不可延迟 ── */
    { .id = HAL_IRQ_CMU_PLL, .preempt = 0U },
    { .id = HAL_IRQ_CMU_FIRC, .preempt = 0U },
    { .id = HAL_IRQ_CMU_SOSC, .preempt = 0U },
    /* ── 优先级 1：故障类 —— 总线错误/bus-off，通信可用性事件 ── */
    { .id = HAL_IRQ_CAN0_BUS, .preempt = 1U },
    { .id = HAL_IRQ_CAN1_BUS, .preempt = 1U },
    { .id = HAL_IRQ_CAN2_BUS, .preempt = 1U },
    { .id = HAL_IRQ_CAN3_BUS, .preempt = 1U },
    /* ── 优先级 2：时间关键收帧 —— 仅在用通道(CAN0/CAN1)享受最高收帧优先 ── */
    { .id = HAL_IRQ_CAN0_MB0_15, .preempt = 2U },
    { .id = HAL_IRQ_CAN1_MB0_15, .preempt = 2U },
    /* ── 优先级 3：周期采样（ADC 结果在寄存器可缓冲，可让位于收帧） ── */
    { .id = HAL_IRQ_ADC0, .preempt = 3U },
    { .id = HAL_IRQ_ADC1, .preempt = 3U },
    /* ── 优先级 4：触发链 / 预留（ADC 已改软件触发，暂不使用） ── */
    { .id = HAL_IRQ_PDB0, .preempt = 4U },
    { .id = HAL_IRQ_PDB1, .preempt = 4U },
    /* ── 优先级 5：可缓冲通信 —— 预留通道(CAN2/CAN3)，不参与实时路径 ── */
    { .id = HAL_IRQ_CAN2_MB0_15, .preempt = 5U },
    { .id = HAL_IRQ_CAN3_MB0_15, .preempt = 5U },
    /* ── 优先级 6：低速 / 调试（shell 串口在内，允许被上述全部打断） ── */
    { .id = HAL_IRQ_UART0_RXTX, .preempt = 6U },
    { .id = HAL_IRQ_UART1_RXTX, .preempt = 6U },
    { .id = HAL_IRQ_UART2_RXTX, .preempt = 6U },
    { .id = HAL_IRQ_UART3_RXTX, .preempt = 6U },
    /* ── B8a：CAN 总线错误中断(CANx_Error_IRQn) ──────────────────
     * 与 CANx_BUS 属**同一类**（故障类），取同一优先级 1。
     * **必须进本表**：`hal_irq_enable` 只置 NVIC 使能位，优先级若不在本表
     * 则留复位默认 0（最高）⇒ 会穿透临界区，违反「临界区不得被优先级 0~4
     * 的 ISR 嵌套」。 */
    { .id = HAL_IRQ_CAN0_ERR, .preempt = 1U },
    { .id = HAL_IRQ_CAN1_ERR, .preempt = 1U },
    { .id = HAL_IRQ_CAN2_ERR, .preempt = 1U },
    /* ── P4：PORTA 引脚中断 —— 休眠唤醒的硬件通路 ─────────────────
     * 唤醒源属"低速/调试"档（**运行期不使能**，只在进休眠前使能、唤醒后
     * 立即禁能），故与 UART 同取 6。 */
    { .id = HAL_IRQ_PORTA, .preempt = 6U },
};

/* 编译期自检：COUNT 必须等于中断 ID 枚举总数（漏项会让某条中断停在默认优先级 0）。 */
_Static_assert(CFG_IRQ_TABLE_COUNT == (uint32_t)HAL_IRQ_ID_NUM,
               "CFG_IRQ_TABLE_COUNT must equal HAL_IRQ_ID_NUM (sync both when adding an IRQ)");

/* 编译期自检：上表**实际填的行数**必须等于 CFG_IRQ_TABLE_COUNT。
 * 前提：声明与定义都不带显式大小（本头文件的 extern 与本处都写 `[]`）。
 * 写 `[COUNT]` 时 `sizeof` 取该大小、断言恒真（假守护）。 */
_Static_assert((sizeof(cfg_irq_table) / sizeof(cfg_irq_table[0])) == (unsigned)CFG_IRQ_TABLE_COUNT,
               "cfg_irq_table entries must equal CFG_IRQ_TABLE_COUNT");
