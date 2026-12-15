/**
 * @file    cfg_cmu_cfg.c
 * @brief   CMU 时钟监测配置表（纯数据，零逻辑）
 *
 * @details 参考钟固定为 SIRC，门限按 dev_pct(%) 由适配层自动计算，表内不填边界值。
 *          当前只监测系统关键时钟 PLL（超限→中断）；FIRC/SOSC 保持关闭，
 *          需要时把 enable 置 true 并按线路动作调整 event。
 *
 *          ⚠ PLL 失锁属安全类事件（优先级 0，穿透临界区），见 cfg_irq.c 的表。
 *
 * @author  binbina
 * @version 1.0.1
 *
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-26 | binbina | 初版：CMU 监测表，仅 PLL 使能（超限走中断） |
 * | V1.0.1 | 2026-10-29 | binbina | 表项改命名初始化：位置初始化在加字段时会静默错位（值落到类型不同的字段上，编译器不报错），命名初始化让漏填字段自动为 0、加字段不影响既有行 |
 *
 * @ingroup cfg_periph
 */

#include "periph/cfg_cmu.h"
#include "hal_cmu.h"        /* hal_cmu_cfg_item_t 完整定义 */

const hal_cmu_cfg_item_t hal_cmu_cfg[] =
{
    { .ch = HAL_CMU_CH_PLL,  .enable = true, .ref_cnt = 5000u, .dev_pct = 5u, .event = HAL_CMU_EVENT_INT,   .cb = NULL },
    { .ch = HAL_CMU_CH_FIRC, .enable = false, .ref_cnt = 5000u, .dev_pct = 5u, .event = HAL_CMU_EVENT_OFF,   .cb = NULL },
    { .ch = HAL_CMU_CH_SOSC, .enable = false, .ref_cnt = 5000u, .dev_pct = 5u, .event = HAL_CMU_EVENT_OFF,   .cb = NULL },
};

const uint16_t hal_cmu_cfg_num =
    (uint16_t)(sizeof(hal_cmu_cfg) / sizeof(hal_cmu_cfg[0]));
