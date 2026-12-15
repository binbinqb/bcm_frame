/**
 * @file ecum.h
 * @brief ECU 生命周期与原子入睡接口
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#ifndef BCM_ECUM_H
#define BCM_ECUM_H
#include "mode_types.h"
typedef enum {
    ECU_STARTUP, /**< 启动。 */
    ECU_RUN, /**< 运行。 */
    ECU_PREPARE, /**< 准备。 */
    ECU_SLEEPING, /**< 已入睡。 */
    ECU_VALIDATING, /**< 验证唤醒。 */
    ECU_OFF         /**< 已关机。 */
} EcuM_State;
typedef enum {
    ECU_KEEP_RUN, /**< 保持运行。 */
    ECU_SLEEP, /**< 请求睡眠。 */
    ECU_SHUTDOWN  /**< 请求关机。 */
} EcuM_Target;
typedef struct {
    uint32_t epoch; /**< 发布新唤醒事实时递增；快照与 mask 必须一致。 */
    uint8_t mask; /**< 本轮原子提取的唤醒位。 */
} EcuM_Wake;
typedef struct {
    EcuM_Wake (*take)(void); /**< 原子提取事件和代数。 */
    Mode_Result (*validate)(uint8_t source); /**< 按源验证，忙表示尚未判定。 */
    Mode_Result (*prepare)(uint32_t transaction, EcuM_Target target); /**< 启动可撤销准备。 */
    Mode_Result (*ready)(uint32_t transaction); /**< 核对当前事务的存储和输出屏障。 */
    Mode_Result (*commit)(uint32_t transaction, uint32_t expected_epoch,
                          EcuM_Target target); /**< 在板级临界区重新检查代数并提交。 */
    void (*abort)(uint32_t transaction); /**< 撤销指定事务的准备副作用。 */
} EcuM_Ports;
typedef struct {
    EcuM_State state; /**< ECU 生命周期。 */
    Mode_Result result; /**< 最近事务结果。 */
    uint32_t transaction; /**< 作业号，零为尚未准备。 */
    uint8_t pending, validated, expired; /**< 每源验证状态。 */
} EcuM_Status;
/**
 * @brief 校验静态配置并初始化状态。
 * @param ports 完整的生命周期端口表。
 * @param prepare_ms 准备超时，1 至 INT32_MAX 毫秒。
 * @param validation_ms 源验证超时，1 至 INT32_MAX 毫秒。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result EcuM_Init(const EcuM_Ports *ports, uint32_t prepare_ms, uint32_t validation_ms);
/**
 * @brief 登记本轮请求。
 * @param target 目标生命周期。
 * @return MODE_OK 表示本次处理成功，其他值描述拒绝、超时或端口故障。
 */
Mode_Result EcuM_Request(EcuM_Target target);
/**
 * @brief 由模式调度任务推进一次状态机。
 * @param now_ms 当前单调毫秒计数，允许回绕。
 * @param allow_power_down 各运行屏障均已满足时为真。
 * @return 无。
 */
void EcuM_MainFunction(uint32_t now_ms, bool allow_power_down);
/**
 * @brief 取得供同一任务读取的状态。
 * @return 未初始化或网络无效返回 NULL，否则返回模块所有的只读状态。
 */
const EcuM_Status *EcuM_GetStatus(void);
#endif
