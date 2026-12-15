/**
 * @file    boot_jump.h
 * @brief   裸跳转到 App 槽：向量表合理性检查 + MSP/PC 交接。
 *
 * @details 跳转前只做**最低限度的可信性检查**（SP 落在 SRAM、PC 落在槽内且
 *          Thumb 位为 1）。镜像内容是否完整由 `boot_image` 负责——两层检查
 *          目的不同：`boot_image` 回答"该不该跑"，本模块回答"跳过去会不会
 *          立刻 HardFault"。
 *
 * @warning **只允许在快路径调用**：本函数不做任何"把硬件还回去"的动作。
 *          若 Boot 已经起过 CAN / SysTick / 串口，必须改走 `hal_reset_system()`
 *          （让 App 从复位向量重新初始化），否则 Boot 开过的中断源会成为 App
 *          的隐患（参考工程 `H:/frame` 的同名结论）。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2 首版：VTOR + MSP/PC 交接，跳前向量检查|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOT_BOOT_JUMP_H
#define BCM_BOOT_BOOT_JUMP_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  检查槽的复位向量是否"跳过去不会立刻炸"。
 * @param[in] slot_base 槽基址。
 * @return true = SP/PC 都合理；false = 拒绝跳转（调用方应留在 Boot）。
 * @note   判定项：SP ∈ SRAM 且 8 B 对齐；PC ∈ [槽内代码区, 槽尾) 且 bit0 = 1。
 */
bool boot_jump_vectors_ok(uint32_t slot_base);

/**
 * @brief  跳转到槽的复位入口（**不返回**；失败则停机等复位）。
 * @param[in] slot_base 槽基址（`BOOTIF_APP_A_BASE` / `BOOTIF_APP_B_BASE`）。
 * @pre    调用方已通过 `boot_image_check()` 与 @ref boot_jump_vectors_ok。
 * @note   顺序：先设 `SCB->VTOR` 再设 MSP——跳转后到 App 的 `SystemInit`
 *         之间若来中断，向量表必须已经指向 App 的。App 自己还会再设一次
 *         （定案 C15），两处同值，幂等。
 */
void boot_jump(uint32_t slot_base);

#ifdef __cplusplus
}
#endif

#endif /* BCM_BOOT_BOOT_JUMP_H */
