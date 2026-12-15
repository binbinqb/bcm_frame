/**
 * @file    boot_flash.h
 * @brief   0x34/0x36/0x37 的 PFlash 后端：只写**非活动槽**，擦除按块惰性推进。
 *
 * @details 后端契约见 `uds_flash.h`（四值返回 + 同参幂等）。本实现的选择：
 *          - `begin` 只校验地址/长度落在目标槽内，**不做任何破坏性动作**
 *            （0x34 的正响应必须先于擦除）；
 *          - `write` 第一次触到某个扇区时才擦（`erased_to` 只前进不回退），
 *            这样 1 KB 块跨 2 KB 扇区的边界不会把刚写的数据擦掉；
 *          - 擦除按"每次 2 个扇区"分拍推进，跨拍返回 PENDING，每 16 拍补一帧
 *            0x78（RCRRP）——每拍都发会把总线刷满，一拍不发会让测试仪在 P2*
 *            到点后放弃；
 *          - `finish` 只做两件事：冲掉不满 8 B 的尾块，然后按镜像头重算 CRC
 *            自检。**自检失败不提交**——提交是 `31 FF03` 的事。
 *
 * @warning 整槽擦除（`31 FF00`）与 0x34/0x36 的惰性擦除共用 `erased_to`：
 *          FF00 完成后 `erased_to` 直接拉到槽尾，后续写入不再重复擦。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2b 首版：惰性擦除 + 8B 对齐累积 + finish 自检|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOT_BOOT_FLASH_H
#define BCM_BOOT_BOOT_FLASH_H

#include <stdint.h>
#include <stdbool.h>

#include "uds_flash.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 取后端端口（四函数指针 + user）——绑给 `Uds_SetFlashPort`。 */
const uds_flash_t *BootFlash_Port(void);

/** @brief 当前下载目标槽的基址（非活动槽）。 */
uint32_t BootFlash_TargetBase(void);

/**
 * @brief  整槽擦除的一拍（`31 FF00` 的实体）。
 * @return UDS_FLASH_OK 擦完；PENDING / RCRRP 未完成；FAIL 擦除出错。
 * @note   第一次调用自动从头开始；中途失败会复位状态，下一轮重新从槽首开始。
 */
Uds_FlashResultType BootFlash_EraseSlotStep(void);

/** @brief 中止事务（会话切换 / S3 超时 / 重开 0x34）：复位全部内部状态。 */
void BootFlash_Abort(void);

#ifdef __cplusplus
}
#endif

#endif /* BCM_BOOT_BOOT_FLASH_H */
