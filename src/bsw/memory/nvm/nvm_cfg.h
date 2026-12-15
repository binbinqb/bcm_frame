/**
 * @file    nvm_cfg.h
 * @brief   Nvm 配置表头文件 —— 逻辑块号 / 队列参数 / nvm 对象声明
 *
 * @details 块号编码与 fee_cfg.h 完全一致: 高字节为逻辑块号(0x10 步进),
 *          低 4 位为 dataset 序号。NVM 层的逻辑块数(12)小于 fee 物理块数(28),
 *          差值即 dataset 展开的副本数(nvm 按 datasetNum 字段索引)。
 *
 * @note    应用层读写时使用 NVM_BLOCK_xxx_DATASETy 完整块号(含 dataset),
 *          如 Nvm_Read(&nvm, NVM_BLOCK_ODO_DATASET0, buf)。
 */

#ifndef _NVM_CFG_H_
#define _NVM_CFG_H_

#include "nvm_types.h"
#include "nvm_extra.h"
#include "nvm.h"
#include "nvm_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @defgroup nvm_cfg_size Nvm 容量参数 */
/** @{ */
#define NVM_BLOCK_NUM    (13)   /**< 逻辑块数(= blockItems 表项数) */
#define NVM_QUEUE_NUM    (13)   /**< 请求队列深度(≥ NVM_BLOCK_NUM) */
/** @} */

/* ── 逻辑块号定义(与 fee_cfg.h 块号一一对应) ──────────────────────── */

/* 高频轮转档 dataset ×3 */
#define NVM_BLOCK_ODO_DATASET0        (0x10)  /**< 里程 */
#define NVM_BLOCK_ODO_DATASET1        (0x11)
#define NVM_BLOCK_ODO_DATASET2        (0x12)
#define NVM_BLOCK_STAT_DATASET0       (0x20)  /**< 车速/能耗统计 */
#define NVM_BLOCK_STAT_DATASET1       (0x21)
#define NVM_BLOCK_STAT_DATASET2       (0x22)
#define NVM_BLOCK_WINDOW_DATASET0     (0x30)  /**< 车窗学习值 */
#define NVM_BLOCK_WINDOW_DATASET1     (0x31)
#define NVM_BLOCK_WINDOW_DATASET2     (0x32)
#define NVM_BLOCK_TPMS_DATASET0       (0x40)  /**< TPMS 学习 */
#define NVM_BLOCK_TPMS_DATASET1       (0x41)
#define NVM_BLOCK_TPMS_DATASET2       (0x42)

/* 安全关键档(TMR) dataset ×3 */
#define NVM_BLOCK_IMMO_DATASET0       (0x50)  /**< IMMO/安全标志 */
#define NVM_BLOCK_IMMO_DATASET1       (0x51)
#define NVM_BLOCK_IMMO_DATASET2       (0x52)
#define NVM_BLOCK_EDR_DATASET0        (0x60)  /**< EDR 碰撞记录 */
#define NVM_BLOCK_EDR_DATASET1        (0x61)
#define NVM_BLOCK_EDR_DATASET2        (0x62)

/* 低频配置档 dataset ×2 */
#define NVM_BLOCK_LIGHT_DATASET0      (0x70)  /**< 灯光配置 */
#define NVM_BLOCK_LIGHT_DATASET1      (0x71)
#define NVM_BLOCK_GLOBAL_DATASET0     (0x80)  /**< BCM 全局配置 */
#define NVM_BLOCK_GLOBAL_DATASET1     (0x81)
#define NVM_BLOCK_AC_DATASET0         (0x90)  /**< AC 记忆 */
#define NVM_BLOCK_AC_DATASET1         (0x91)
#define NVM_BLOCK_DTC_DATASET0        (0xa0)  /**< DTC 快照 */
#define NVM_BLOCK_DTC_DATASET1        (0xa1)

/* 产线一次写档 dataset ×1 */
#define NVM_BLOCK_VIN_DATASET0        (0xb0)  /**< VIN */
#define NVM_BLOCK_VARIANT_DATASET0    (0xc0)  /**< 变种编码 */
#define NVM_BLOCK_DID_DATASET0        (0xd0)  /**< 可写 DID 打包快照（M2-02） */

/** @brief nvm 对象(块表/状态机/方法/运行时聚合), main 层经 Nvm_Configure(&nvm) 注入 */
extern const NvmType nvm;

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _NVM_CFG_H_ */
