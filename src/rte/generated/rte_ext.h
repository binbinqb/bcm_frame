/**
 * @file rte_ext.h
 * @brief 端口读写包装与任务入口（生成物）
 *
 * @details 生成物，勿手改。由 scripts/gen_rte.py 从 sig-model.json + ports json 生成；
 *          重新生成必须逐字节一致（--check 门禁）。
 *
 * @author  binbina
 *
 * @ingroup cfg_rte
 */

#ifndef RTE_EXT_H
#define RTE_EXT_H

#include "rte.h"
#include "rte_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief bench_mode（RX ENUM_RAW） */
Rte_StatusType Rte_Read_BenchMode(int32_t *value, Rte_MetaType *meta);

/** @brief bench_u16（RX PHYS_MILLI, mV） */
Rte_StatusType Rte_Read_BenchU16(int32_t *value, Rte_MetaType *meta);

/** @brief cmd_mode（TX ENUM_RAW） */
Rte_StatusType Rte_Write_CmdMode(int32_t value, Rte_TicketType *ticket);
Rte_StatusType Rte_Override_CmdMode(int32_t value, uint32_t lease_ms, Rte_TicketType *ticket);

/** @brief cmd_scaled（TX PHYS_MILLI, mV） */
Rte_StatusType Rte_Write_CmdScaled(int32_t value, Rte_TicketType *ticket);

/** @brief local_key1（RX BOOL） */
Rte_StatusType Rte_Read_LocalKey1(int32_t *value, Rte_MetaType *meta);

/** @brief local_key2（RX BOOL） */
Rte_StatusType Rte_Read_LocalKey2(int32_t *value, Rte_MetaType *meta);

/** @brief local_key3（RX BOOL） */
Rte_StatusType Rte_Read_LocalKey3(int32_t *value, Rte_MetaType *meta);

/** @brief local_poti（RX PHYS_MILLI, V） */
Rte_StatusType Rte_Read_LocalPoti(int32_t *value, Rte_MetaType *meta);

/** @brief local_led_r（TX BOOL） */
Rte_StatusType Rte_Write_LocalLedR(int32_t value, Rte_TicketType *ticket);
Rte_StatusType Rte_Override_LocalLedR(int32_t value, uint32_t lease_ms, Rte_TicketType *ticket);
/** @brief 解除保护闭锁（业务按 recovery_policy 调用） */
Rte_StatusType Rte_Reauthorize_LocalLedR(void);

/** @brief local_led_g（TX BOOL） */
Rte_StatusType Rte_Write_LocalLedG(int32_t value, Rte_TicketType *ticket);
Rte_StatusType Rte_Override_LocalLedG(int32_t value, uint32_t lease_ms, Rte_TicketType *ticket);
/** @brief 解除保护闭锁（业务按 recovery_policy 调用） */
Rte_StatusType Rte_Reauthorize_LocalLedG(void);

/** @brief local_led_b（TX BOOL） */
Rte_StatusType Rte_Write_LocalLedB(int32_t value, Rte_TicketType *ticket);
/** @brief 解除保护闭锁（业务按 recovery_policy 调用） */
Rte_StatusType Rte_Reauthorize_LocalLedB(void);

/** @brief 任务 body 的入口（Begin → runnables → End） */
void rte_task_body(void);

/* 内核用的字段分发（由本文件生成，rte.c 只调用） */
Rte_StatusType rte_ext_fetch(uint16_t port, const cfg_sig_frame_u *frame, int32_t *value);
Rte_StatusType rte_ext_check(uint16_t port, int32_t value);
Rte_StatusType rte_ext_apply(uint16_t port, cfg_sig_frame_u *frame, int32_t value);

#ifdef __cplusplus
}
#endif

#endif /* RTE_EXT_H */
