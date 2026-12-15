/**
 * @file    cfg_pdur.h
 * @brief   PduR / LSduR 的静态配置表（板级最小集）
 *
 * @details 首版只解决"IF 路由"这一件事，三张表：
 *
 * | 表 | 作用 | 谁用 |
 * |---|---|---|
 * | `cfg_pdur_rx_if` | 下层 RxPduId → 上层 I-PDU（含目的模块与路由组） | PduR |
 * | `cfg_pdur_tx_if` | 上层 I-PDU → 下层 TxPduId | PduR |
 * | `cfg_lsdur_lower`| 下层 PduId → 归属（PduR / CanTp / CanNm） | LSduR |
 *
 * @section CFG_PDUR_WHY 为什么"归属"和"路由"要分两张表
 * LSduR 回答的是"这条下层 PDU 该交给哪个上层模块"（PduR/TP/NM），
 * PduR 回答的是"交给 PduR 的那条，具体路由到哪个上层 I-PDU"。
 * 合成一张表会把"TP 的 N-PDU 不是完整诊断 SDU"这条边界糊掉 ——
 * 设计文档明确要求两者不混（§6）。
 *
 * @note  上层 I-PDU 号是**项目定义**的编号，不是 AUTOSAR 标准值；
 *        台架用小整数便于对读，正式矩阵到位后只换这张表。
 *
 * @author  binbina
 * @version V1.3.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.2.0 | 2026-10-28 | binbina | 新增 `CFG_PDUR_PDU_TX_PERIOD`（0x0202，发 0x622，独立组 1） |
 * | V1.3.0 | 2026-10-28 | binbina | 新增 `0x0203`~`0x0205`（发 0x623~0x625），与 0x0202 同组同周期以制造常态积压 |
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：IF 路由表与 LSduR 归属表合同（T09） |
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：LSduR 表项加 `dir`（收发独立编号空间，同值不同对象） |
 *
 * @ingroup cfg_pdur
 */
#ifndef CFG_PDUR_H
#define CFG_PDUR_H

#include <stdint.h>

#include "pdur.h"
#include "lsdur.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 路由组数量（位图宽度；首版只要 1 组，留 8 组够分段启停） */
#define CFG_PDUR_GROUP_NUM       (8U)

/** @brief 台架用上层 I-PDU 号（项目定义） */
#define CFG_PDUR_PDU_RX_STAT     ((pdur_pdu_id_t)0x0100U)  /**< 0x621 状态量 */
#define CFG_PDUR_PDU_RX_CMD      ((pdur_pdu_id_t)0x0101U)  /**< 0x123 控制量 */
#define CFG_PDUR_PDU_TX_STAT     ((pdur_pdu_id_t)0x0200U)  /**< 发 0x621 */
#define CFG_PDUR_PDU_TX_CMD      ((pdur_pdu_id_t)0x0201U)  /**< 发 0x123 */
#define CFG_PDUR_PDU_TX_PERIOD   ((pdur_pdu_id_t)0x0202U)  /**< 发 0x622（Com 周期帧，
                                                                 独立 PDU 组 1） */
/* 0x0203~0x0205 与 0x0202 同组同周期：制造"一拍多到期"的常态积压，
 * 让 tx_dropped_offline 板级可达（M1 最后一项边角）。 */
#define CFG_PDUR_PDU_TX_PERIOD3  ((pdur_pdu_id_t)0x0203U)  /**< 发 0x623 */
#define CFG_PDUR_PDU_TX_PERIOD4  ((pdur_pdu_id_t)0x0204U)  /**< 发 0x624 */
#define CFG_PDUR_PDU_TX_PERIOD5  ((pdur_pdu_id_t)0x0205U)  /**< 发 0x625 */

/** @brief 一条 IF 接收路由：下层 RxPduId → 上层 I-PDU */
typedef struct {
    uint8_t        lower_pdu;  /**< CanIf RxPduId */
    pdur_pdu_id_t  upper_pdu;  /**< 上层 I-PDU 号 */
    pdur_dest_t    dest;       /**< 交给哪个上层模块 */
    uint8_t        group;      /**< 路由组（0..CFG_PDUR_GROUP_NUM-1） */
} cfg_pdur_rx_if_t;

/** @brief 一条 IF 发送路由：上层 I-PDU → 下层 TxPduId */
typedef struct {
    pdur_pdu_id_t upper_pdu;   /**< 上层 I-PDU 号 */
    uint8_t       lower_pdu;   /**< CanIf TxPduId */
    pdur_dest_t   dest;        /**< 确认回给哪个上层模块（**必须显式**：
                                    收发 I-PDU 号不一定相同，靠 Rx 表反查会丢确认） */
    uint8_t       group;       /**< 路由组 */
} cfg_pdur_tx_if_t;

/**
 * @brief 下层 PDU 的归属（LSduR 的分发表，**按方向分键**）
 *
 * @details CanIf 的 RxPduId 与 TxPduId 是**两张独立表的索引**：
 *          数值相同不代表同一个对象（Rx 0 可以是 0x621，Tx 0 可以是另一帧）。
 *          因此键必须是 `(lower_pdu, dir)` 二元组 —— 只按数值查会让
 *          "Rx 0 归 CanTp、Tx 0 归 PduR"这种正常配置无法表达。
 */
typedef struct {
    uint8_t       lower_pdu;   /**< CanIf RxPduId 或 TxPduId（含义由 @ref dir 决定） */
    lsdur_dir_t   dir;         /**< 这条归属属于接收还是发送 */
    lsdur_owner_t owner;       /**< 交给谁 */
} cfg_lsdur_lower_t;

/** @brief 表访问器（const 指针 + 条数；调用方不拥有） */
const cfg_pdur_rx_if_t *cfg_pdur_rx_if(uint8_t *num);
const cfg_pdur_tx_if_t *cfg_pdur_tx_if(uint8_t *num);
const cfg_lsdur_lower_t *cfg_lsdur_lower(uint8_t *num);

#ifdef __cplusplus
}
#endif

#endif /* CFG_PDUR_H */
