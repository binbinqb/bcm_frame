/**
 * @file nm.h
 * @brief 双网络 NM 门面及后端配置
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#ifndef BCM_NM_H
#define BCM_NM_H
#include "mode_types.h"
typedef enum {
    NM_CANNM, /**< CanNm 测试配置。 */
    NM_SIMPLE_MASTER, /**< 主节点。 */
    NM_SIMPLE_SLAVE   /**< 从节点。 */
} Nm_Protocol;
typedef enum {
    NM_SLEEP, /**< 总线睡眠。 */
    NM_REPEAT, /**< 重复报文。 */
    NM_NORMAL, /**< 正常通信。 */
    NM_READY, /**< 就绪待眠。 */
    NM_PREPARE /**< 准备入睡。 */
} Nm_State;
typedef struct {
    Nm_Protocol protocol; /**< 每网唯一后端。 */
    uint8_t rx_pdu, tx_pdu, node, peer; /**< CanIf 下标、本节点与主节点地址。 */
    uint32_t cycle_ms, repeat_ms, monitor_ms, prepare_ms; /**< 测试或产品标定。 */
} Nm_Config;
typedef Mode_Result (*Nm_Send)(uint8_t pdu, const uint8_t data[8]);
typedef struct {
    Nm_State state; /**< 协议状态。 */
    Mode_Result result; /**< 发送结果或从端失联。 */
    bool held, waiting_tx, peer_lost; /**< 本地占用、确认在途、主帧失联。 */
} Nm_Status;
/**
 * @brief 校验静态配置并初始化状态。
 * @param cfg 按网络顺序排列的两个协议配置。
 * @param send 只提交请求的发送端口，完成事件另行上报。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result Nm_Init(const Nm_Config cfg[MODE_NET_COUNT], Nm_Send send);
/**
 * @brief 登记本轮请求。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @param hold 真为请求，假为释放。
 * @param now_ms 当前单调毫秒计数，允许回绕。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result Nm_Request(uint8_t net, bool hold, uint32_t now_ms);
/**
 * @brief 记录指定网络的被动启动事件。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @param now_ms 当前单调毫秒计数，允许回绕。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result Nm_PassiveStart(uint8_t net, uint32_t now_ms);
/**
 * @brief 按配置的接收 PDU 将完整帧交给对应网络。
 * @param pdu 本方向 CanIf PDU 索引。
 * @param data 接收缓冲区，仅在调用期间有效。
 * @param len 接收帧字节数，测试协议要求 8。
 * @param now_ms 当前单调毫秒计数，允许回绕。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result Nm_Receive(uint8_t pdu, const uint8_t *data, uint8_t len, uint32_t now_ms);
/**
 * @brief 结束该 PDU 当前唯一的发送事务。
 * @param pdu 本方向 CanIf PDU 索引。
 * @param result 本次下层发送结果。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result Nm_TxConfirmation(uint8_t pdu, Mode_Result result);
/**
 * @brief 由模式调度任务推进一次状态机。
 * @param now_ms 当前单调毫秒计数，允许回绕。
 * @return 无。
 */
void Nm_MainFunction(uint32_t now_ms);
/**
 * @brief 取得供同一任务读取的状态。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @return 未初始化或网络无效返回 NULL，否则返回模块所有的只读状态。
 */
const Nm_Status *Nm_GetStatus(uint8_t net);
#endif
