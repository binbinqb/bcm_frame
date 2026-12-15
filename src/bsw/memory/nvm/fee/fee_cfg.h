/**
 * @file    fee_cfg.h
 * @brief   Fee 配置表头文件 —— 块号编码 / 容量参数 / fee 对象声明
 *
 * @details 块号编码规则(与 nvm_cfg.h 保持一致, 高 4 位为块号、低 4 位为 dataset 序号):
 *          - 高字节按 0x10 步进分配逻辑块(0x10/0x20/.../0xc0)
 *          - 低 4 位 = dataset 实例号, 如 FEE_BLOCK_ODO_DATASET1 = 0x11
 *          - fee 每个逻辑块 × dataset 均为独立物理块实例
 *
 *          三档 dataset 策略(设计文档 hal_design_DFlash.md 第七节):
 *          | 档位       | dataset | 块                              |
 *          |-----------|---------|--------------------------------|
 *          | 高频轮转   | ×3      | ODO/STAT/WINDOW/TPMS           |
 *          | 安全 TMR  | ×3      | IMMO/EDR                        |
 *          | 低频配置   | ×2      | LIGHT/GLOBAL/AC/DTC            |
 *          | 产线一次写 | ×1      | VIN/VARIANT                     |
 *
 * @note    fee 数据尺寸 = nvm 数据尺寸 + CRC8(1B), 见 fee_cfg.c 的块表。
 */

#ifndef _FEE_CFG_H_
#define _FEE_CFG_H_

#include "fee_types.h"
#include "nvm_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @defgroup fee_cfg_size Fee 容量参数 */
/** @{ */

#include "nvm_layout.h"
#define FEE_BLOCK_NUM         (33)   /**< fee 物理块实例总数（含 DID 快照块）。 */
#define FEE_JOBS_BUFF_NUM     (2)    /**< job 缓冲个数(用户 job + 系统 job) */
/** @} */

/* ── 高频轮转档: dataset ×3 ───────────────────────────────────────── */
















/* ── 安全关键档(TMR): dataset ×3 ─────────────────────────────────── */








/* ── 低频配置档: dataset ×2 ──────────────────────────────────────── */
















/* ── 产线一次写档: dataset ×1 ────────────────────────────────────── */




/** @brief fee 对象(扇区/块/方法/运行时聚合), main 层经 Fee_Configure(&fee) 注入 */
extern const FeeType fee;
bool Fee_BindLayout(const FeeType *obj);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _FEE_CFG_H_ */
