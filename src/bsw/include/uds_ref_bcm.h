/**
 * @file uds_ref_bcm.h
 * @brief T16a 参考 UDS 移植：项目隔离端口。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#ifndef UDS_REF_BCM_H
#define UDS_REF_BCM_H
#include "hal_comm.h"

typedef struct {
    uint32_t received; /**< 完整请求交付次数。 */
    uint32_t rejected; /**< 队列满或端点忙拒绝次数。 */
    uint32_t faults; /**< 释放、传输、状态查询失败累计。 */
    uint32_t sec_bench_pass; /**< 两实例直通次数之和。 */
    uint32_t reset_committed; /**< 全屏障后复位次数，最多一次。 */
    uint8_t session[2]; /**< 已提交会话，std/ext。 */
    uint8_t security[2]; /**< 两实例独立等级。 */
} uds_ref_bcm_stats_t;
/** @brief 在 CanTp 已初始化且全空闲时接管；与旧 UDS 互斥，重复成功初始化幂等。
 * @return HAL_OK 成功；HAL_ERR_BUSY 所有权/占用冲突；其他失败返回 HAL_ERR_PARAM。
 */
hal_status_t UdsRefBcm_Init(void);
/** @brief 在 CanTp 泵之后同任务调用，最大间隔 5 ms；未初始化无操作。 */
void UdsRefBcm_MainFunction(void);
/** @brief 读取同任务统计快照；out 为 NULL 时无操作，不清统计。 */
void UdsRefBcm_GetStats(uds_ref_bcm_stats_t *out);
#endif
