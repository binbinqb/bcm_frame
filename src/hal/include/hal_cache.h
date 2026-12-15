/**
 * @file hal_cache.h
 * @brief 片内 Flash 缓存控制及命中统计，区域与测量限制见 cache/readme.md。
 * @author  binbina
 * @version V1.0.2
 * @ingroup hal_cache
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_CACHE_H
#define HAL_CACHE_H

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_cache flash 加速 cache
 * @brief CACHE 外设的开关、region 可缓存性、失效与命中率测量 @{
 */

/** @brief cache 失效（flush）方式 */
typedef enum {
    HAL_CACHE_FLUSH_BY_EN_TOGGLE = 0,
    HAL_CACHE_FLUSH_BY_FLS_PULSE,
} hal_cache_flush_mode_t;

/**
 * @brief 初始化 cache 模块（幂等）
 * @return HAL_OK 初始化成功（含重复初始化）
 * @return HAL_ERR_HARDWARE 回读校验失败（配置未生效）
 */
hal_status_t hal_cache_init(void);

/**
 * @brief 使能 cache（按推荐策略写 CTRL）
 * @return HAL_OK 操作成功
 * @return HAL_ERR_HARDWARE 回读校验失败
 */
hal_status_t hal_cache_enable(void);

/**
 * @brief 旁路 cache（`CTRL = 0`，用于对照实验与故障降级）
 * @details 仅用于对照实验与故障降级，正常运行不应调用。
 * @return HAL_OK 操作成功
 */
hal_status_t hal_cache_disable(void);

/**
 * @brief 查询 cache 当前是否使能
 * @return true `CTRL.EN == 1`
 * @return false 已旁路
 */
bool hal_cache_is_enabled(void);

/**
 * @brief 设置两个 region 的可缓存性位
 * @param [in] r0_cacheable `R0_MODE` 目标值：true 可缓存 / false 不可缓存
 * @param [in] r2_cacheable `R2_MODE` 目标值：true 可缓存 / false 不可缓存
 * @return HAL_OK 操作成功
 * @return HAL_ERR_HARDWARE 回读校验失败
 */
hal_status_t hal_cache_region_set(bool r0_cacheable, bool r2_cacheable);

/** @brief 使 cache 中所有行失效 */
hal_status_t hal_cache_flush(hal_cache_flush_mode_t mode);

/**
 * @brief 读回 `CACHE->CTRL` 原始值（诊断用）
 * @return CTRL 寄存器当前值
 */
uint32_t hal_cache_ctrl_raw(void);

/**
 * @brief 读命中计数器
 * @return `CACHE->HCNT` 当前值（32 位，未使能计数时为 0）
 */
uint32_t hal_cache_hit_count(void);

/**
 * @brief 读未命中计数器
 * @return `CACHE->MCNT` 当前值（32 位，未使能计数时为 0）
 */
uint32_t hal_cache_miss_count(void);

/** @brief 清零命中/未命中计数器 */
void hal_cache_counter_reset(void);

/**
 * @brief 探测某地址的可缓存性（耗时法，零插桩测量原语）
 * @param [in] addr 被测地址（须 4 字节对齐；只读，不修改任何 flash）
 * @param [in] repeat 重复读次数，建议 10000
 * @param [out] cycles 重复读消耗的 CPU 周期数（DWT CYCCNT 差值；越小越可能命中）
 * @param [out] hit 命中计数器当前值（绝对值，不可跨次比较，仅供诊断）
 * @param [out] miss 未命中计数器当前值（同上）
 * @return HAL_OK 探测完成
 * @return HAL_ERR_PARAM addr 未 4 字节对齐 / 任一出参为 NULL / repeat 为 0
 * @pre @ref hal_systick_init 已调用（否则 cycles 恒为 0）
 */
hal_status_t hal_cache_probe(uint32_t addr, uint32_t repeat,
                             uint32_t *cycles, uint32_t *hit, uint32_t *miss);

/**
 * @}
 */

#ifdef __cplusplus
}
#endif

#endif /* HAL_CACHE_H */
