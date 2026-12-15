/**
 * @file hal_cmu.h
 * @brief 时钟频率监测。中断回调必须短且不阻塞。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_CMU_H
#define HAL_CMU_H

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 被监测的时钟通道 */
typedef enum {
    HAL_CMU_CH_PLL  = 0,   /**< 监测 PLL 时钟（SDK 通道 CMUP） */
    HAL_CMU_CH_FIRC = 1,   /**< 监测 FIRC 时钟（SDK 通道 CMUF） */
    HAL_CMU_CH_SOSC = 2,   /**< 监测外部晶振/振荡器时钟（SDK 通道 CMUS） */

    HAL_CMU_CH_NUM         /**< 通道数量 */
} hal_cmu_ch_t;

/* 超限动作 */
typedef enum {
    HAL_CMU_EVENT_OFF   = 0,  /**< 只测不动作，上层轮询读故障标志 */
    HAL_CMU_EVENT_INT   = 1,  /**< 超限 → 触发 CMU 中断 */
    HAL_CMU_EVENT_RESET = 2   /**< 超限 → MCU 复位（无中断） */
} hal_cmu_event_t;

/* 超限回调（可选） */

/**
 * @brief 超限回调原型
 * @param ch 触发故障的通道
 * @param high true=频率偏高, false=频率偏低
 * @note 触发于中断上下文，应尽量短小（只置标志/发事件，不做耗时操作）。
 */
typedef void (*hal_cmu_cb_t)(hal_cmu_ch_t ch, bool high);

typedef struct hal_cmu_cfg_item {
    hal_cmu_ch_t    ch;       /**< 被监测的时钟通道 */
    bool            enable;   /**< 是否使能本通道监测 */
    uint32_t        ref_cnt;  /**< 参考钟计数窗口（默认 5000；越大越准但响应越慢） */
    uint32_t        dev_pct;  /**< 允许偏差百分比 1~50，门限按 ±dev_pct% 自动算 */
    hal_cmu_event_t event;    /**< 超限动作：OFF / INT / RESET */
    hal_cmu_cb_t    cb;       /**< 超限回调（可 NULL；仅 event=INT 时有效） */
} hal_cmu_cfg_item_t;

/* API（由 hal_cmu_<mcu>.c 实现） */

/**
 * @brief 初始化并启动 CMU 监测（按 cfg_cmu 表配置各通道）
 * @return @ref hal_status_t
 * @retval HAL_OK 全部使能通道配置成功
 * @retval HAL_ERR_PARAM cfg 表项参数非法（dev_pct 越界）
 * @retval HAL_ERR_HARDWARE 通道模块时钟使能/频率查询失败
 * @note 任一使能通道配置失败即返回，上层按安全策略决定是否停车。
 */
hal_status_t hal_cmu_init(void);

/**
 * @brief 单独启动某通道监测（若 init 时该通道未使能，可后续补启）
 * @param [in] ch 目标通道
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（含已运行时的幂等返回）
 * @retval HAL_ERR_PARAM 通道号越界
 * @retval HAL_ERR_NOT_INIT 该通道未经 init 配置
 */
hal_status_t hal_cmu_start(hal_cmu_ch_t ch);

/**
 * @brief 停止某通道监测
 * @param [in] ch 目标通道
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（含已停止时的幂等返回）
 * @retval HAL_ERR_PARAM 通道号越界
 * @retval HAL_ERR_NOT_INIT 该通道未经 init 配置
 */
hal_status_t hal_cmu_stop(hal_cmu_ch_t ch);

/**
 * @brief 读取某通道是否发生超限故障
 * @param [in] ch 目标通道
 * @param [out] high 输出：频率偏高标志（可为 NULL）
 * @param [out] low 输出：频率偏低标志（可为 NULL）
 * @param [out] fault 输出：综合故障标志 = high 或 low（可为 NULL）
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（无故障也返回 HAL_OK，看 fault 取值）
 * @retval HAL_ERR_PARAM 通道号越界
 * @note 故障标志由 ISR 锁存，本接口只读不清除； 处理完毕后调用 hal_cmu_clear() 清标志并恢复监测。
 */
hal_status_t hal_cmu_is_fault(hal_cmu_ch_t ch, bool *high, bool *low, bool *fault);

/**
 * @brief 清除某通道故障标志并恢复监测（故障处理完毕后调用）
 * @param [in] ch 目标通道
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM 通道号越界
 * @retval HAL_ERR_NOT_INIT 该通道未经 init 配置
 * @note 仅当事件动作非 RESET 时恢复监测，防止复位型通道被误重启。
 */
hal_status_t hal_cmu_clear(hal_cmu_ch_t ch);

#ifdef __cplusplus
}
#endif

#endif /* HAL_CMU_H */
