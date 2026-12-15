/**
 * @file    boot_slot.c
 * @brief   当前运行槽判定实现（唯一读 `SCB->VTOR` 的地方）
 * @details 见 @ref boot_slot.h 的说明。这里的比较是**单向**的：
 *          只有"不小于 B 槽基址"才算 B，其余一律当 A。
 *
 *          为什么这样够用：A/B 两槽是互斥的完整镜像，VTOR 只会是
 *          `0x10000`（A）或 `0x88000`（B）；Boot 自己是 `0x0`，
 *          归到 A 分支不影响任何调用点（Boot 侧调用点在跳转之前）。
 *
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者   | 说明 |
 * |-------|------------|--------|------|
 * |1.0.0  |2026-11-04  |binbina|首版：从 boot_confirm.c / uds_tp_cantp.c 收敛而来|
 */
#include "boot_slot.h"

#include "boot_layout.h"
#include "drivers/cpu/cva/CVM014x.h"   /* SCB->VTOR */

uint8_t BootSlot_Current(void)
{
    return (SCB->VTOR >= BOOTIF_APP_B_BASE) ? (uint8_t)BOOT_SLOT_B : (uint8_t)BOOT_SLOT_A;
}

uint32_t BootSlot_Base(void)
{
    return (BootSlot_Current() == (uint8_t)BOOT_SLOT_B) ? BOOTIF_APP_B_BASE
                                                        : BOOTIF_APP_A_BASE;
}
