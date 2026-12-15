/**
 * @file hal_can_rx_match.h
 * @brief 按接收滤波表映射逻辑邮箱号，三个 CAN 实例共用。
 * @author binbina
 * @version V1.2.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-02 | binbina | 从 hal_can0/1 的私有实现抽出：纯函数、显式未匹配、可主机验证 |
 * | V1.1.0 | 2026-11-05 | binbina | 匹配语义改为"类型只作首选、数值兜底"（与生产实际行为一致）；此前严格版从未被 ISR 调用，测试与生产是两段代码 |
 * | V1.1.1 | 2026-12-15 | binbina | 显式包含 NULL 的定义，移动邮箱匹配背景到 CAN 文档 |
 * | V1.2.0 | 2026-12-15 | binbina | 明确候选邮箱与真实帧类型的边界 |
 * @ingroup hal_can
 * | V1.2.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_CAN_RX_MATCH_H
#define HAL_CAN_RX_MATCH_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "hal_types.h"   /* hal_can_mb_filter_t / hal_can_id_type_t */

/** @brief `hal_can_rx_match_mb()` 的"没有任何滤波器匹配"返回值 */
#define HAL_CAN_RX_MB_NONE   (0xFFU)

/**
 * @brief 按配置的滤波表为一个已收到的帧求逻辑邮箱号（= 表项索引）。
 * @param [in] filter 滤波表（可为 NULL，此时返回 @ref HAL_CAN_RX_MB_NONE）
 * @param [in] num 表项数
 * @param [in] id 帧 ID（11 位或 29 位，由 @p is_ext 决定解释方式）
 * @param [in] is_ext 该帧是否为 29 位扩展帧
 * @return 匹配到的表项索引（`0 .. num-1`）；无匹配返回 @ref HAL_CAN_RX_MB_NONE。
 * @note 纯函数：只做整数比较，无静态状态、无寄存器访问、可在 ISR 里调用。
 */
static inline uint8_t hal_can_rx_match_mb(const hal_can_mb_filter_t *filter,
                                          uint8_t num, uint32_t id, bool is_ext)
{
    uint8_t i;
    uint8_t fallback = (uint8_t)HAL_CAN_RX_MB_NONE;

    if ((filter == NULL) || (num == 0U)) {
        return (uint8_t)HAL_CAN_RX_MB_NONE;
    }
    for (i = 0U; i < num; i++) {
        uint32_t mask = filter[i].mask;
        bool     want_ext;

        if ((id & mask) != (filter[i].id & mask)) {
            continue;       /* 数值+掩码不符：不是候选 */
        }
        want_ext = (filter[i].id_type == HAL_CAN_ID_EXT) ? true : false;
        if (want_ext == is_ext) {
            return i;       /* 类型一致：首选 */
        }
        if (fallback == (uint8_t)HAL_CAN_RX_MB_NONE) {
            fallback = i;
        }
    }
    return fallback;
}

#endif /* HAL_CAN_RX_MATCH_H */
