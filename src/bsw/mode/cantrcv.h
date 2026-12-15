/**
 * @file cantrcv.h
 * @brief 按真实器件能力操作收发器
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#ifndef BCM_CANTRCV_H
#define BCM_CANTRCV_H
#include "mode_types.h"
typedef enum {
    TRCV_NORMAL, /**< 正常。 */
    TRCV_STANDBY, /**< 待机。 */
    TRCV_WAKE, /**< 唤醒。 */
    TRCV_UNKNOWN  /**< 未知。 */
} CanTrcv_Mode;
typedef struct {
    uint8_t modes; /**< 第 n 位表示支持命令 n。 */
    bool fixed_normal; /**< 仅由已核实的硬接线置真。 */
    Mode_Result (*command)(uint8_t net, CanTrcv_Mode mode); /**< 按网络驱动控制脚。 */
    Mode_Result (*feedback)(uint8_t net, CanTrcv_Mode *mode); /**< 读取硬件模式。 */
    Mode_Result (*wake_reason)(uint8_t net, uint32_t *reason); /**< 读取硬件唤醒原因。 */
} CanTrcv_Port;
typedef struct {
    CanTrcv_Mode commanded, verified; /**< 最近受理的命令与实际反馈。 */
    bool fixed; /**< 固定接线事实，区别于回读。 */
} CanTrcv_Status;
/**
 * @brief 校验静态配置并初始化状态。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @param port 指定网络的板级能力表。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result CanTrcv_Init(uint8_t net, const CanTrcv_Port *port);
/**
 * @brief 按能力提交请求，受理后等待独立反馈。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @param mode 目标器件模式。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result CanTrcv_SetMode(uint8_t net, CanTrcv_Mode mode);
/**
 * @brief 读取反馈，失败时清除旧的验证结果。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result CanTrcv_Refresh(uint8_t net);
/**
 * @brief 从器件端口读取唤醒原因。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @param reason 成功时写入端口提供的原因。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result CanTrcv_ReadWake(uint8_t net, uint32_t *reason);
/**
 * @brief 取得供同一任务读取的状态。
 * @param net 网络索引，范围为 0 至 MODE_NET_COUNT−1。
 * @return 未初始化或网络无效返回 NULL，否则返回模块所有的只读状态。
 */
const CanTrcv_Status *CanTrcv_GetStatus(uint8_t net);
#endif
