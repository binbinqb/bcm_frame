/**
 * @file hal_can_rx_cvm014x.h
 * @brief 在 SDK 解锁邮箱前读取当前物理邮箱控制字。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 三个实例共用按字寻址的 CS 读取 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_CAN_RX_CVM014X_H
#define HAL_CAN_RX_CVM014X_H

#include <stdint.h>
#include "drivers/flexcan/flexcan_drv.h"

/* 与 SDK 的区域步长保持一致。offset 是字索引，必须先定位再解引用。 */
static inline uint32_t can_read_rx_cs(const FlexCanDrvType *drv, uint8_t mb)
{
    uint32_t base = FlexCanReg_GetMsgBufferStartAddr(drv->flexCanReg);
    uint8_t  sel  = FlexCanReg_GetRegionDataSizeSel(drv->flexCanReg, 0U);
    uint32_t words;
    uint32_t byte_size;
    uint32_t offset;

    switch (sel) {
    case FLEXCANDRV_MB_SIZE_BYTE_8:  byte_size = 16U; break;
    case FLEXCANDRV_MB_SIZE_BYTE_16: byte_size = 24U; break;
    case FLEXCANDRV_MB_SIZE_BYTE_32: byte_size = 40U; break;
    default:                         byte_size = 72U; break;   /* BYTE_64 */
    }
    words = byte_size / 4U;
    if (sel == FLEXCANDRV_MB_SIZE_BYTE_8) {
        offset = words * (uint32_t)mb;
    } else if (sel == FLEXCANDRV_MB_SIZE_BYTE_16) {
        offset = (words * (uint32_t)mb) + (2U * ((uint32_t)mb / 21U));
    } else if (sel == FLEXCANDRV_MB_SIZE_BYTE_32) {
        offset = (words * (uint32_t)mb) + (8U * ((uint32_t)mb / 12U));
    } else {
        offset = (words * (uint32_t)mb) + (2U * ((uint32_t)mb / 7U));
    }

    return ((const volatile uint32_t *)(uintptr_t)base)[offset];
}

#endif
