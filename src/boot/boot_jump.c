/**
 * @file    boot_jump.c
 * @brief   裸跳转实现（CMSIS：`__set_MSP` / `SCB->VTOR`）。
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2 首版|
 */

#include "boot_jump.h"

#include "boot_layout.h"
#include "drivers/cpu/cva/CVM014x.h"   /* CMSIS: __set_MSP / SCB / __WFI */

/** @brief 栈顶允许的区间：SRAM_L 底 ~ SRAM_U 顶（含顶端，栈按"满减"生长）。 */
#define BOOT_JUMP_SP_MIN   (0x1FFF0000UL)
#define BOOT_JUMP_SP_MAX   (BOOTIF_SRAM_U_TOP)

bool boot_jump_vectors_ok(uint32_t slot_base)
{
    uint32_t const *vec = (uint32_t const *)(uintptr_t)slot_base;
    uint32_t sp = vec[0];
    uint32_t pc = vec[1];

    if ((sp < BOOT_JUMP_SP_MIN) || (sp > BOOT_JUMP_SP_MAX))
    {
        return false;
    }
    if ((sp & 0x7UL) != 0UL)          /* AAPCS：栈必须 8 B 对齐 */
    {
        return false;
    }
    if ((pc < (slot_base + BOOTIF_APP_CODE_OFF)) || (pc >= (slot_base + BOOTIF_APP_SIZE)))
    {
        return false;
    }
    if ((pc & 1UL) == 0UL)            /* Thumb 位：Cortex-M 只能跳到 Thumb 代码 */
    {
        return false;
    }

    return true;
}

void boot_jump(uint32_t slot_base)
{
    uint32_t const *vec = (uint32_t const *)(uintptr_t)slot_base;
    uint32_t sp = vec[0];
    uint32_t pc = vec[1];

    SCB->VTOR = slot_base;            /* 先给中断找对表，再换栈 */
    __set_MSP(sp);
    ((void (*)(void))pc)();

    /* 理论不可达：App 的复位处理不会返回。若真返回（向量表与镜像不匹配），
     * 绝不"顺手"往下跑——关中断睡下等复位。 */
    __disable_irq();
    for (;;)
    {
        __WFI();
    }
}
