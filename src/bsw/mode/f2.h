/**
 * @file f2.h
 * @brief 双网栈产品装配入口
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#ifndef BCM_F2_H
#define BCM_F2_H
#include "bswm.h"
#include "cantrcv.h"
typedef struct {
    ComM_Send request_mode; /**< T18 接口；MODE_OK 仅表示受理。 */
    uint32_t confirm_ms; /**< 通信确认时限。 */
    uint32_t prepare_ms; /**< 下电准备时限。 */
    uint32_t validate_ms; /**< 唤醒验证时限。 */
    Nm_Config nm[MODE_NET_COUNT]; /**< NM 路由及协议参数。 */
    CanTrcv_Port trcv[MODE_NET_COUNT]; /**< 收发器能力。 */
    EcuM_Ports power; /**< 存储/输出屏障与板级原子提交。 */
    uint8_t group[MODE_NET_COUNT]; /**< 每网独占的 Com 组。 */
    Mode_Result (*permit)(bool diag, bool prog); /**< 服务准入。 */
} F2_Config;
/**
 * @brief 查询无法交付给 NM 的通知数。
 * @return 收发通知拒绝计数之和，按 uint32_t 自然回绕。
 */
uint32_t F2_RouteErrors(void);
/**
 * @brief 在 Com、CanIf 和 LSduR 初始化后装配模式栈。
 * @param cfg 每网绑定与已实现的非阻塞服务端口。
 * @return 成功返回 MODE_OK；失败时禁止周期执行。
 */
Mode_Result F2_Init(const F2_Config *cfg);
/**
 * @brief 在板级周期上下文中推进已装配的双网模式栈。
 * @param now_ms 单调毫秒时刻。
 * @param in 产品本轮服务需求与输出准备事实。
 * @return 动作返回值，未完成装配时返回 MODE_INVALID。
 */
Mode_Result F2_Run(uint32_t now_ms, const BswM_Input *in);
#endif
