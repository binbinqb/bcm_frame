/**
 * @file trcv_tja1042.h
 * @brief EVK TJA1042 收发器端口（NORMAL / STANDBY 由 STB 脚控制）。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 增加 EVK 双路 TJA1042 收发器端口 |
 */
#ifndef TRCV_TJA1042_H
#define TRCV_TJA1042_H

#include "cantrcv.h"

/**
 * @brief 取得 TJA1042 端口能力表。
 * @return 指向静态能力表的指针；NET0 对应 CAN0（PTC1），NET1 对应 CAN1（PTE13）。
 * @note 能力表只声明 NORMAL/STANDBY；TJA1042 无模式反馈和唤醒原因引脚。
 */
const CanTrcv_Port *TrcvTja1042_Port(void);

#endif
