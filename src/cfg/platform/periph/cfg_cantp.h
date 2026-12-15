/**
 * @file cfg_cantp.h
 * @brief CanTp 静态配置与映射访问器。
 * @details T14b 项目接口；静态资源，同一通信任务串行调用。尚未上板验证。
 *
 * | npdu | 角色 | CAN ID | IDE | CanIf PduId |
 * |------|------|--------|-----|-------------|
 * | 0 | RX 数据（槽 0）/ RX FC（槽 1），PCI 分诊 | 0x7A0 | 标准 | RX 2 |
 * | 1 | TX FC（槽 0） | 0x7A0 | 标准 | TX 6 |
 * | 2 | TX 数据（槽 1） | 0x7A8 | 标准 | TX 7 |
 * | 3 | RX 数据（槽 2）/ RX FC（槽 3） | 0x18DA3310 | 扩展 | RX 3 |
 * | 4 | TX FC（槽 2） | 0x18DA3310 | 扩展 | TX 8 |
 * | 5 | TX 数据（槽 3） | 0x18DA1033 | 扩展 | TX 9 |
 *
 * 测试仪永远只在请求 ID 上发帧，故"数据 RX"与"FC RX"必须共用同一 CAN ID；
 * 核心按 PCI 类型分诊（T14 合同 §4.1.1 #7）。
 *
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 建立 CanTp 平台配置与映射访问器 |
 */
#ifndef CFG_CANTP_H
#define CFG_CANTP_H

#include "cantp.h"
#include "canif.h"

typedef struct {
    uint16_t npdu; /**< 通用 N-PDU 编号。 */
    uint8_t canif_tx_pdu; /**< CanIf TX 下标，必须单射。 */
    uint32_t id; /**< 用于 cfgcheck 核对的 CAN ID。 */
    uint8_t id_type; /**< HAL_CAN_ID_STD 或 HAL_CAN_ID_EXT。 */
} cfg_cantp_tx_map_t;

typedef struct {
    uint16_t instance; /**< 核心实例下标。 */
    uint16_t npdu; /**< 通用 N-PDU 编号。 */
    uint8_t canif_rx_pdu; /**< CanIf RX 下标。 */
    uint32_t id; /**< 用于 cfgcheck 核对的 CAN ID。 */
    uint8_t id_type; /**< HAL_CAN_ID_STD 或 HAL_CAN_ID_EXT。 */
} cfg_cantp_rx_map_t;

typedef struct {
    uint16_t rx_sdu; /**< 回显来源 RX 槽。 */
    uint16_t tx_sdu; /**< 回显目的 TX 槽。 */
} cfg_cantp_echo_t;


/** @brief 返回不可变核心配置，调用方不拥有资源。
 * @return 整个程序生命周期有效的只读表。
 */
const cantp_cfg_t *cfg_cantp_config(void);

/** @brief 返回不可变 TX 映射，调用方不拥有资源。
 * @param[out] num 非空时写入条数，允许 NULL。
 * @return 整个程序生命周期有效的只读表。
 */
const cfg_cantp_tx_map_t *cfg_cantp_npdu_tx(uint8_t *num);

/** @brief 返回不可变 RX 映射，调用方不拥有资源。
 * @param[out] num 非空时写入条数，允许 NULL。
 * @return 整个程序生命周期有效的只读表。
 */
const cfg_cantp_rx_map_t *cfg_cantp_npdu_rx(uint8_t *num);

/** @brief 返回不可变回显配对，调用方不拥有资源。
 * @param[out] num 非空时写入条数，允许 NULL。
 * @return 整个程序生命周期有效的只读表。
 */
const cfg_cantp_echo_t *cfg_cantp_echo(uint8_t *num);

#endif
