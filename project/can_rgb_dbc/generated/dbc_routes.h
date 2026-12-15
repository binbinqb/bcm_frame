/**
 * @file dbc_routes.h
 * @brief 自动生成的 DbcComm 路由，请修改 DBC、网络配置或模板。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 生成消息表与类型化业务接口 |
 * | V1.1.0 | 2026-12-15 | Codex | 按独立矩阵生成通道配置、周期调度及超时替代值 |
 */
#ifndef GENERATED_DBC_ROUTES_H
#define GENERATED_DBC_ROUTES_H

#include "hal_comm.h"
#include "can0.h"
#include "can1.h"

/** @brief 主循环启动 CAN 前调用一次，独占厂家消息表和接收订阅。 */
void dbc_routes_init(void);

/** @brief 主循环在 HAL 轮询后调用，按毫秒时基处理超时和发送。 */
void dbc_routes_poll(void);

/* on 接收只读临时信号，fill 填写本次发送值。指针仅在回调期间有效。
 * request 由主循环请求发送。相同报文的请求合并，周期专用模式忽略事件。 */
#define CAN1_BUTTONS_CMD_CHANNEL (1U)
void on_can1_buttons_cmd(const struct can1_buttons_cmd_t *signals);
#define CAN0_LED_STATUS_CHANNEL (0U)
void fill_can0_led_status(struct can0_led_status_t *signals);
void request_can0_led_status(void);
#define CAN0_LED_STATUS_EVENT 1U

#endif
