/**
 * @file    pdur.h
 * @brief   PDU 路由器（PduR）—— 首版只做 IF 路由：CanIf ↔ Com/Dcm
 *
 * @details 职责只有一条：**按静态表把 PDU 从下层送到上层，或反过来**。
 *          每件"做"都配一条"不做"：
 *
 * | 做 | 不做 |
 * |---|---|
 * | 下层 RxPduId → 上层 I-PDU（含目的模块与路由组） | 不解析信号、不做周期（Com 的事） |
 * | 上层 I-PDU → 下层 TxPduId（调 `CanIf_Transmit`） | 不拥有缓冲/队列（CanIf 已有） |
 * | 路由组启停；未知路径**显式拒绝并计数** | 不做跨总线路由（首版默认关闭） |
 * | 把确认按同一张表映射回上层 | 不判定"成功/失败"语义（原样透传） |
 *
 * @section PDUR_WHY 为什么"未知路径"必须计数而不是静默丢
 * 静默丢的表现是"上层收不到帧、所有计数都是 0"，现场只能猜。
 * 这里把三种"没送到"分开计：
 *   - `rx_unknown_lower`：LSduR 就没认出这条下层 PDU（表缺项）；
 *   - `rx_group_off`：认出来了，但所在路由组被关；
 *   - `rx_no_upper`：路由成功，但目的模块还没注册回调（M2 的 Com 还没接）。
 * 三者对应的修法完全不同，混成一个数等于没数。
 *
 * @note    本层**不拥有任何缓冲**：Rx 直接透传指针（调用上下文内有效），
 *          Tx 直接把调用方的指针交给 CanIf（CanIf 立即拷入自己的 FIFO）。
 *          TP 的"缓冲申请/复制/完成/取消"合同在 T14 单独定义，不在这里假装。
 * @warning 同一路由组的状态是**全局**的（位图），没有 per-destination 语义；
 *          需要分组精细控制时再加表，不要把组号语义提前发明出来。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：IF 路由合同、路由组、三类丢帧计数（T09） |
 *
 * @ingroup bsw_pdur
 */
#ifndef PDUR_H
#define PDUR_H

#include <stdbool.h>
#include <stdint.h>

#include "hal_comm.h"   /* hal_status_t */
#include "canif.h"      /* canif_pdu_id_t —— 下层 PDU 编号空间 */

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 上层 I-PDU 号（项目定义；不是 AUTOSAR 标准值） */
typedef uint16_t pdur_pdu_id_t;

/** @brief 上层目的模块 */
typedef enum {
    PDUR_DEST_NONE = 0,   /**< 未指定（配置错误，Init 拒绝） */
    PDUR_DEST_COM  = 1,   /**< 普通通信（M2） */
    PDUR_DEST_DCM  = 2,   /**< 诊断（M3） */
    PDUR_DEST_NUM
} pdur_dest_t;

/**
 * @brief 上层接收指示：`upper_pdu` 是路由后的 I-PDU 号（不是下层 PduId）
 * @param[in] upper_pdu 上层 I-PDU 号
 * @param[in] data      载荷（借用，回调返回即失效）
 * @param[in] len       长度
 * @param[in] rx_at_ms  **HAL 的 ISR 观测时刻**（不是本回调的执行时刻）——
 *                      原样透传，供 Com 做超时/时戳；本层不解释、不修正
 */
typedef void (*pdur_rx_indication_t)(pdur_pdu_id_t upper_pdu, const uint8_t *data,
                                     uint8_t len, uint32_t rx_at_ms);

/** @brief 上层发送确认：result 原样来自 CanIf（含超时/取消） */
typedef void (*pdur_tx_confirmation_t)(pdur_pdu_id_t upper_pdu, hal_status_t result);

/** @brief PduR 统计（**每个计数都要有消费者**：`pdur stat`） */
typedef struct {
    uint32_t rx_routed;          /**< 成功路由到上层的帧数 */
    uint32_t rx_group_off;       /**< 因路由组关闭被丢弃的帧数 */
    uint32_t rx_no_upper;        /**< 路由到了，但目的模块未注册回调 */
    uint32_t rx_unknown_lower;   /**< 下层 PDU 不在 Rx 路由表 */
    uint32_t tx_requested;       /**< 上层请求发送的次数（含随后被拒的） */
    uint32_t tx_rejected_group;  /**< 因路由组关闭被拒绝 */
    uint32_t tx_rejected_unknown;/**< 上层 I-PDU 不在 Tx 路由表 */
    uint32_t tx_accepted;        /**< 真正交给 CanIf 且被受理的次数 */
    uint32_t tx_rejected_lower;  /**< CanIf 拒绝（驱动忙/未启动/bus-off），原样上报上层 */
    uint32_t tx_confirmed;       /**< 收到成功确认 */
    uint32_t tx_failed;          /**< 收到失败/取消确认 */
    uint32_t tx_unknown_conf;    /**< 下层 TxPduId 不在表里的确认（配置漂移） */
} pdur_stats_t;

/**
 * @brief 初始化：缓存表指针、打开全部路由组
 * @return HAL_OK；配置表为空/目的非法时 HAL_ERR_PARAM
 * @note  幂等；可在 `CanIf_Init` 之后、控制器 start 之前调用。
 */
hal_status_t PduR_Init(void);

/**
 * @brief 注册上层模块的回调（可只注册其中一个）
 * @param[in] dest 目的模块（@ref pdur_dest_t，`PDUR_DEST_NONE/NUM` 非法）
 * @param[in] rx   接收指示（NULL 表示不接收，帧会计入 `rx_no_upper`）
 * @param[in] tx   发送确认（NULL 表示不关心确认）
 * @return HAL_OK / HAL_ERR_PARAM / HAL_ERR_NOT_INIT
 */
hal_status_t PduR_RegisterUpper(pdur_dest_t dest, pdur_rx_indication_t rx,
                                pdur_tx_confirmation_t tx);

/**
 * @brief 开/关一个路由组
 * @param[in] group 组号（0..CFG_PDUR_GROUP_NUM-1）
 * @param[in] on    true=参与路由；false=该组的收发全部拒绝（计数区分）
 * @return HAL_OK / HAL_ERR_PARAM（组号越界）
 */
hal_status_t PduR_SetRoutingGroup(uint8_t group, bool on);

/**
 * @brief 查询路由组状态
 * @param[in] group 组号
 * @return true=开；越界返回 false
 */
bool PduR_IsRoutingGroupOn(uint8_t group);

/**
 * @brief 上层请求发送（Com/Dcm 调用）
 * @param[in] upper_pdu 上层 I-PDU 号
 * @param[in] data      载荷（本函数不保留指针）
 * @param[in] len       长度
 * @return HAL_OK 已交给 CanIf 并被受理；HAL_ERR_NOT_INIT；HAL_ERR_PARAM（未知路径/组关）；
 *         其它为 CanIf 的原始错误码（不吞不改写）
 * @note  组关时返回 `HAL_ERR_PARAM` 且 `tx_rejected_group` 增长；
 *        未知路径同样返回 `HAL_ERR_PARAM`，用统计区分原因。
 */
hal_status_t PduR_Transmit(pdur_pdu_id_t upper_pdu, const uint8_t *data, uint8_t len);

/**
 * @brief 下层接收上行（由 LSduR 调用，不直接注册给 CanIf）
 * @param[in] lower_pdu 下层 RxPduId
 * @param[in] data      载荷（仅本次调用内有效，本层不保留）
 * @param[in] len       长度
 * @param[in] rx_at_ms  ISR 观测时刻（透传给上层，不解释）
 */
void PduR_RxIndicationFromLower(canif_pdu_id_t lower_pdu, const uint8_t *data, uint8_t len,
                                uint32_t rx_at_ms);

/**
 * @brief 下层发送确认上行（由 LSduR 调用）
 * @param[in] lower_pdu 下层 TxPduId
 * @param[in] result    CanIf 的确认结果（原样透传给上层）
 */
void PduR_TxConfirmationFromLower(canif_pdu_id_t lower_pdu, hal_status_t result);

/**
 * @brief 取统计快照
 * @param[out] out 输出（NULL 时不做任何事）
 */
void PduR_GetStats(pdur_stats_t *out);

#ifdef __cplusplus
}
#endif

#endif /* PDUR_H */
