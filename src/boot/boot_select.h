/**
 * @file    boot_select.h
 * @brief   启动决策：每次复位"跑哪个槽 / 留在 Boot"的唯一裁决点。
 * @details 决策顺序（设计定案 §3.2，**顺序不可换**）：
 * @code
 *   1. Meta 读不到                          ⇒ 留在 Boot（等刷写）
 *   2. 逐槽头校验                            ⇒ 失败按 EMPTY 处理（只降级内存视图，不写闪存）
 *   3. 选候选：
 *      a) PENDING 且 attempts < 上限         ⇒ 选它（先落盘 attempts+1 再跑）
 *      b) PENDING 次数耗尽                   ⇒ 内存判 BAD 并尝试持久化
 *      c) preferred 指向 CONFIRMED 且可跑    ⇒ 选它
 *      d) 另一个 CONFIRMED 且可跑            ⇒ 选它
 *      e) 都不成立                           ⇒ 留在 Boot
 *   4. PENDING 启动前必须先成功持久化 attempts+1；
 *      提交失败 ⇒ 禁止启动该 PENDING，改选 CONFIRMED
 * @endcode
 *
 *          **本模块不读 Flash 镜像**：镜像头校验与全量 CRC 的结果由调用方
 *          （boot_image，P2）以 @ref boot_slot_view_t 注入。把"看镜像"和
 *          "做决定"拆开，决策逻辑才能在主机上穷举测试。
 *
 *          **EMPTY 槽绝不自动运行**（含"槽里有数据但 Meta 说 EMPTY"的产线
 *          直烧残留）：镜像必须先经 `31 FF03` 登记为 PENDING 才有被选择的
 *          资格，否则等于绕过试运行确认（定案 §9.5）。
 *
 * @warning 判 BAD / attempts 记账的持久化失败**不能被吞掉**：
 *          BAD 写失败 ⇒ 本次仍不选该槽（内存视图已降级）；
 *          attempts 写失败 ⇒ 本次不启动该 PENDING。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P0 首版：四态候选裁决 + attempts 预算闸门|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOT_BOOT_SELECT_H
#define BCM_BOOT_BOOT_SELECT_H

#include <stdint.h>
#include <stdbool.h>

#include "boot_meta.h"

/** @brief PENDING 槽的试运行预算（次）。定案 §1：上限 3。 */
#ifndef BOOT_SELECT_MAX_ATTEMPTS
#define BOOT_SELECT_MAX_ATTEMPTS   (3U)
#endif

/**
 * @brief 调用方注入的单槽"镜像可跑性"视图（由 boot_image 校验后填写）。
 */
typedef struct
{
    bool hdr_valid;      /**< 32 B 镜像头校验通过（magic/版本/长度/头CRC/安全计数）。 */
    bool img_crc_valid;  /**< 全量 CRC 通过（按镜像头 expected_image_crc32 重算比对）。 */
} boot_slot_view_t;

/** @brief 决策结果。 */
typedef enum
{
    BOOT_SELECT_STAY = 0,  /**< 留在 Bootloader 模式（等诊断仪刷写）。 */
    BOOT_SELECT_RUN  = 1   /**< 跳转运行 chosen_slot 指向的槽。 */
} boot_select_outcome_t;

/**
 * @brief  执行一次启动决策（可能伴随 Meta 持久化：attempts 记账 / 判 BAD）。
 * @param[in]  meta        当前 Meta 记录（来自 @ref boot_meta_load）。
 * @param[in]  meta_valid  Meta 是否有效（false = 双副本都无效）。
 * @param[in]  view        两槽镜像视图，下标 0 = APP_A，1 = APP_B。
 * @param[in]  io          Flash 接缝（用于 attempts 记账与判 BAD 的持久化）。
 * @param[out] chosen_slot 选中的槽号（仅返回 RUN 时有意义）。
 * @return BOOT_SELECT_RUN 跳转；BOOT_SELECT_STAY 留在 Boot。
 * @note   返回 RUN 时 Meta 已完成记账：选中的 PENDING 槽 attempts 已 +1 落盘。
 */
boot_select_outcome_t boot_select_run(const boot_meta_t *meta, bool meta_valid,
                                      const boot_slot_view_t view[],
                                      const boot_meta_io_t *io,
                                      uint8_t *chosen_slot);

#endif /* BCM_BOOT_BOOT_SELECT_H */
