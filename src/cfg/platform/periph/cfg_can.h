/**
 * @file    cfg_can.h
 * @brief   CAN 通道配置表契约（CVM014x）
 *
 * @details 本头只声明"板级 CAN 通道表"的形状：**哪几路 CAN、用哪个 HAL 实例、
 *          是否启用、挂哪张 MB/滤波/波特率表**。真正的数据在 `cfg_can.c`。
 *
 *          @section CFG_CAN_LAYOUT 表结构与固定槽位
 *          表**固定 3 个槽位**（对应 HAL 已实现的 CAN0/1/2），未启用的槽位
 *          用 `bus = NULL` + `enabled = 0` 占位：
 *          - 好处：`hal_can.c` 的遍历/访问器不需要为"裁剪后表变短"改逻辑，
 *            越界检查口径（`idx < CFG_CAN_COUNT`）恒定；
 *          - 代价：`can list` 会把未启用通道显示成 `(no bus)` —— 这是**有意可见**，
 *            比"通道凭空消失"更容易排查。
 *
 * @note 通道参数由 cfg_tool 从 bcm_l1/cfg.yaml 生成。当前 CAN0 为 250 kbit/s，
 *       CAN1 为 500 kbit/s。槽位编号跨裁剪保持不变。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | 1.0.0 | 2026-10-27 | binbina | 初版：CAN 进 Kconfig 后补齐板级通道表契约；固定 3 槽位 + bring-up 最小 MB 表 |
 * | V1.1.0 | 2026-12-15 | binbina | 校正双路波特率说明与配置来源 |
 *
 * @ingroup cfg_periph
 */
#ifndef CFG_CAN_H
#define CFG_CAN_H

#include <stdint.h>

#include "hal_fwd.h"        /* hal_can_t —— 前向声明，表里只存指针 */
#include "hal_types.h"      /* hal_can_mb_cfg_t / hal_can_mb_filter_t —— 表项内嵌指针 */

/**
 * @brief 一个 CAN 通道的板级配置
 * @details 纯数据，无逻辑；由 `hal_can.c` 在 start_all/start_ch 时读取并注入
 *          `bus->mb_cfg`，适配层 init 时消费。
 */
typedef struct {
    const char             *name;    /**< 通道名（调试显示 / `can list`） */
    hal_can_t              *bus;     /**< HAL 实例；NULL = 该槽位未启用 */
    uint8_t                 enabled; /**< 1 = 参与 start_all/stop_all；0 = 跳过 */
    const hal_can_mb_cfg_t *mb;      /**< MB/滤波/波特率表；enabled=1 时不得为 NULL */
} cfg_can_channel_t;

/** @brief 板级 CAN 通道表（固定 3 槽：CAN0/1/2，未启用项 bus=NULL） */
extern const cfg_can_channel_t cfg_can_channels[];

/**
 * @brief 通道表槽位数（**固定 3**，与 HAL 已实现的 CAN0/1/2 对齐）
 * @note  不能用 `sizeof` 从 `extern` 不完整数组推：数组在头里是 `[]`，
 *        长度只有 .c 知道。这里显式给常量，改槽位数必须同时改本宏与表体。
 */
#define CFG_CAN_COUNT   (3U)

#endif /* CFG_CAN_H */
