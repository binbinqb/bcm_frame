/**
 * @file bswm.h
 * @brief 模式规则及动作端口
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#ifndef BCM_BSWM_H
#define BCM_BSWM_H
#include "comm.h"
#include "nm.h"
#include "ecum.h"
typedef struct {
    bool programming; /**< 编程保持。 */
    bool diagnostic; /**< 服务请求，须同时有有效租约。 */
    bool outputs_ready; /**< 输出模块允许推进下电准备。 */
    uint8_t service_net; /**< 当前编程/诊断所用网络。 */
} BswM_Input;
typedef struct {
    Mode_Result (*group)(uint8_t net, bool tx, bool rx); /**< 切换普通通信组。 */
    Mode_Result (*permit)(bool diagnostic, bool programming); /**< 服务准入动作。 */
} BswM_Ports;
/**
 * @brief 绑定通信组和服务准入动作。
 * @param ports 单任务调用的非阻塞动作端口。
 * @return 有效时返回 MODE_OK，否则返回 MODE_INVALID。
 */
Mode_Result BswM_Init(const BswM_Ports *ports);
/**
 * @brief 采集一轮事实，应用通信组及服务许可并推进 ECU 状态。
 * @param now_ms 单调毫秒时刻。
 * @param input 本轮输入快照。
 * @return 动作结果；递归调用返回 MODE_BUSY。
 */
Mode_Result BswM_MainFunction(uint32_t now_ms, const BswM_Input *input);
#endif
