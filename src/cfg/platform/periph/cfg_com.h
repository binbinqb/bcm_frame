/**
 * @file    cfg_com.h
 * @brief   Com 的静态表（台架最小集，来源 = 台架 DBC + 台架策略）
 *
 * @details 两张表：
 *
 * | 表 | 字段 | 说明 |
 * |---|---|---|
 * | TX | pdu / cycle_ms / min_interval_ms / group / dlc | cycle=0 表示事件型 |
 * | RX | pdu / timeout_first_ms / timeout_after_ms / group / dlc | 0 = 不监督 |
 *
 * @warning **台架阶段 TX 周期先设为 0（事件型）**：T12 的信号打包还没接，
 *          周期发送没有数据来源；若此刻开周期，`bench_canif` 会看到"没人敲命令
 *          也有 0x621"，把 B7/B9 的增量判据搅乱。等 T12 接上 codec 再开周期，
 *          届时只改这张表。
 *
 * @note  周期/超时数值当前是**台架策略**（100 ms / 500 ms / 200 ms），
 *        不是量产参数；正式矩阵与整车策略到位后只换表，不改代码。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：Com 台架配置表合同（T11） |
 *
 * @ingroup cfg_com
 */
#ifndef CFG_COM_H
#define CFG_COM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief I-PDU 组数量（收/发共用组号） */
#define CFG_COM_GROUP_NUM   (8U)

/** @brief 一条 TX PDU 的调度参数 */
typedef struct {
    uint16_t pdu;             /**< 上层 I-PDU 号（PduR 路由表里登记的那个） */
    uint16_t cycle_ms;        /**< 周期（0 = 事件型） */
    uint16_t min_interval_ms; /**< 事件最小间隔（0 = 不限） */
    uint8_t  group;           /**< I-PDU 组 */
    uint8_t  dlc;             /**< 长度（1..8） */
} cfg_com_tx_t;

/** @brief 一条 RX PDU 的超时参数 */
typedef struct {
    uint16_t pdu;              /**< 上层 I-PDU 号 */
    uint16_t timeout_first_ms; /**< 首帧门限（0 = 不监督） */
    uint16_t timeout_after_ms; /**< 后续帧门限（0 = 不监督） */
    uint8_t  group;            /**< I-PDU 组 */
    uint8_t  dlc;              /**< 长度（1..8） */
} cfg_com_rx_t;

const cfg_com_tx_t *cfg_com_tx(uint8_t *num);
const cfg_com_rx_t *cfg_com_rx(uint8_t *num);

#ifdef __cplusplus
}
#endif

#endif /* CFG_COM_H */
