/**
 * @file    cfg_irq.h
 * @brief   中断优先级配置表 — 接口定义
 *
 * @details 每个用到的可屏蔽中断一条：**MCU 中断 ID**（`hal_irq_id_t` = 平台契约）
 *          + 抢占优先级（数值越小优先级越高）。
 *
 *          中断使能/禁能仍由各外设 HAL 的 init/deinit 负责，本表只配优先级。
 *          ID → IRQn 映射在 hal_irq_cvm014x.c 适配层，cfg 层零 SDK（架构铁律）。
 *
 * @author  binbina
 * @version 1.0.0
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：中断优先级配置表声明 |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_IRQ_H
#define CFG_IRQ_H

#include <stdint.h>
#include "hal_types.h"       /* hal_irq_id_t — 中断 ID 数据契约 */

/**
 * @brief 中断优先级配置条目
 */
typedef struct {
    hal_irq_id_t id;    /**< MCU 中断 ID（平台契约；见 hal_types.h 的 @warning） */
    uint8_t preempt;    /**< 抢占优先级 0~15，数值越小优先级越高 */
} hal_irq_cfg_t;

/**
 * @brief 中断优先级配置表（定义见 cfg_irq.c）
 *
 * @note 表项数是**芯片级常量**，不随实例裁剪变化 —— 见 cfg_irq.c 的说明。
 */
extern const hal_irq_cfg_t cfg_irq_table[];

/** @brief 配置表项数（extern 数组无法在头文件用 sizeof 求表长，用显式宏） */
#define CFG_IRQ_TABLE_COUNT (23U)

#endif /* CFG_IRQ_H */
