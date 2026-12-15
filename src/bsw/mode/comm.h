/**
 * @file comm.h
 * @brief 通信需求与实际模式接口
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#ifndef BCM_COMM_H
#define BCM_COMM_H
#include "mode_types.h"
typedef Mode_Result (*ComM_Send)(uint8_t net, Mode_Level target, uint32_t id);
typedef struct {
    Mode_Level requested; /**< 本地业务需求。 */
    Mode_Level target; /**< 最近一次提交目标。 */
    Mode_Level actual; /**< 最近已确认模式。 */
    Mode_Result result; /**< 最近切换结果。 */
    uint32_t id; /**< 本网络事务号。 */
    bool diagnostic_held; /**< 本轮尚未到期的诊断租约。 */
    bool pending; /**< 等待 T18 确认。 */
} ComM_Status;
/**
 * @brief 初始化两网仲裁器，清除用户请求与旧事务。
 * @param send T18 模式提交函数。
 * @param timeout_ms 确认时限，1 至 INT32_MAX 毫秒。
 * @return 有效时返回 MODE_OK，否则返回 MODE_INVALID。
 */
Mode_Result ComM_Init(ComM_Send send, uint32_t timeout_ms);
/**
 * @brief 更新指定用户的请求，MODE_NO 释放该槽。
 * @param net 网络下标。
 * @param user 用户槽下标。
 * @param mode 允许 NO、SILENT 或 FULL。
 * @return 参数和初始化状态有效时返回 MODE_OK。
 */
Mode_Result ComM_Request(uint8_t net, uint8_t user, Mode_Level mode);
/**
 * @brief 建立或更新该网络诊断会话的租约。
 * @param net 诊断网络。
 * @param now_ms 单调毫秒时刻。
 * @param lease_ms 租期，1 至 INT32_MAX 毫秒。
 * @return 无效请求返回 MODE_INVALID。
 */
Mode_Result ComM_HoldDiagnostic(uint8_t net, uint32_t now_ms, uint32_t lease_ms);
/**
 * @brief 提前释放该网络的诊断租约。
 * @param net 诊断网络。
 * @return 网络有效且已初始化时返回 MODE_OK。
 */
Mode_Result ComM_ReleaseDiagnostic(uint8_t net);
/**
 * @brief 由 BswM 更新编程保持，独立于应用用户槽。
 * @param net 网络下标。
 * @param held 有编程请求时为真。
 * @return 无效网络或未初始化返回 MODE_INVALID。
 */
Mode_Result ComM_SetProgramming(uint8_t net, bool held);
/**
 * @brief 在单一任务上下文中完成一次仲裁和超时处理。
 * @param net 网络下标。
 * @param now_ms 单调毫秒时刻。
 * @param nm_keeps_network 协议要求继续保持总线。
 * @return 无，切换结果见 ComM_GetStatus。
 */
void ComM_MainFunction(uint8_t net, uint32_t now_ms, bool nm_keeps_network);
/**
 * @brief 提交一次匹配在途事务的真实模式确认。
 * @param net 网络下标。
 * @param id 对应 T18 事务号。
 * @param actual T18 确认的模式或 UNKNOWN。
 * @param result T18 完成结果。
 * @return 接受通知返回 MODE_OK，过期或错网返回 MODE_INVALID。
 */
Mode_Result ComM_Confirm(uint8_t net, uint32_t id, Mode_Level actual, Mode_Result result);
/**
 * @brief 记录 T18 独立模式事件，作废旧事务。
 * @param net 网络下标。
 * @param actual 最新已知模式，失去可观测性时传 UNKNOWN。
 * @return 网络和模式有效时返回 MODE_OK。
 */
Mode_Result ComM_Observe(uint8_t net, Mode_Level actual);
/**
 * @brief 查询任务上下文内的仲裁状态。
 * @param net 网络下标。
 * @return 只读借用指针；网络无效或未初始化返回 NULL。
 */
const ComM_Status *ComM_GetStatus(uint8_t net);
#endif
