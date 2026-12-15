/**
 * @file    lsdur.h
 * @brief   下层 SDU 分发（LSduR）—— CanIf 与 PduR / CanTp / CanNm 之间的分诊台
 *
 * @details 只回答一个问题：**这条下层 PDU 该交给谁**（PduR / CanTp / CanNm）。
 *          它不做路由、不解析、不缓冲。首版只有 PduR 一个真实归属，
 *          T14b 的 TP 走 CANIF_LINK_TP 直连；LSDUR_OWNER_CANTP 保留不用。
 *
 * @section LSDUR_WHY 为什么不直接让 CanIf 注册三个回调
 * CanIf 的链路枚举（IF/TP/NM）是**上层模块种类**，不是**具体 PDU 的归属**；
 * 同一条链路上将来会有"这条给 Com、那条给 Dcm"的细分。把归属表放在
 * LSduR 一处，CanIf 只管"这条 PDU 属于哪条链路"，改动不会漏到 CanIf 里。
 *
 * @note    未登记的 PDU **拒绝并计数**（`rx_unknown_lower`），不猜、不广播。
 * @warning 本层不拥有缓冲：Rx 直接透传指针；需要跨调用的数据由上层自己拷。
 *          把 CanTp 的单个 N-PDU 当成完整诊断 SDU 是典型越界用法，本层不提供这种便利。
 *
 * @author  binbina
 * @version V1.1.1
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：LSduR 分诊合同与统计（T09） |
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：归属键加 `lsdur_dir_t`（CanIf 的 Rx/Tx PduId
 * 是独立编号空间）；统计拆出 `tx_conf_owner_absent` | | V1.1.1 | 2026-11-01 | binbina | 注明 TP 直连与
 * LSduR 预留裁定，逻辑不变 | | V1.2.0 | 2026-11-03 | binbina | 新增 NM 路由检查与唯一收发端口登记接口 |
 *
 * @ingroup bsw_pdur
 */
#ifndef LSDUR_H
#define LSDUR_H

#include <stdint.h>

#include "hal_comm.h"
#include "canif.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 下层 PDU 的归属模块 */
typedef enum {
    LSDUR_OWNER_NONE = 0,  /**< 未指定（配置错误） */
    LSDUR_OWNER_PDUR = 1,  /**< 普通 I-PDU 路由 */
    LSDUR_OWNER_CANTP = 2, /**< 传输协议（T14） */
    LSDUR_OWNER_CANNM = 3, /**< 网络管理（T31） */
    LSDUR_OWNER_NUM
} lsdur_owner_t;

/**
 * @brief 归属的方向
 * @note  CanIf 的 RxPduId 与 TxPduId 是独立编号空间，必须带方向才能唯一确定对象。
 */
typedef enum {
    LSDUR_DIR_RX = 0, /**< 接收方向（CanIf RxPduId） */
    LSDUR_DIR_TX = 1  /**< 发送方向（CanIf TxPduId） */
} lsdur_dir_t;

/** @brief LSduR 统计 */
typedef struct {
    uint32_t rx_routed;            /**< 成功转交归属模块的帧数 */
    uint32_t rx_unknown_lower;     /**< 表里没有这条下层 PDU（配置缺项） */
    uint32_t rx_owner_absent;      /**< 归属模块尚未接入（如 TP 未实现） */
    uint32_t tx_conf_routed;       /**< 成功转交的发送确认数 */
    uint32_t tx_conf_unknown;      /**< 找不到归属的发送确认 */
    uint32_t tx_conf_owner_absent; /**< 确认的归属模块尚未接入（**与 Rx 分开**：
                                        混进 rx_owner_absent 会污染方向口径） */
} lsdur_stats_t;

/**
 * @brief 初始化：缓存分发表
 * @return HAL_OK；表为空时 HAL_ERR_PARAM
 */
hal_status_t LsduR_Init(void);
/**
 * @brief 检查指定方向的 PDU 是否归属网络管理。
 * @param lower_pdu CanIf 对应方向的编号。
 * @param dir 接收或发送方向。
 * @return 已初始化且配置了该归属时为真。
 */
bool LsduR_IsNmRoute(canif_pdu_id_t lower_pdu, lsdur_dir_t dir);

/**
 * @brief 注册唯一 NM 收发端口。
 * @param rx 接收回调。
 * @param tx 确认回调。
 * @return HAL_OK 或初始化、参数、占用错误。
 */
hal_status_t LsduR_RegisterNm(canif_rx_link_cb_t rx, canif_tx_confirm_cb_t tx);

/**
 * @brief 下层接收上行（注册给 CanIf 的 IF 链路）
 * @param[in] rx_pdu_id 下层 RxPduId
 * @param[in] data      载荷（仅本次调用内有效）
 * @param[in] len       长度
 * @param[in] rx_at_ms  HAL 的 ISR 观测时刻（原样转交下游，本层不解释）
 */
void LsduR_RxIndication(canif_pdu_id_t rx_pdu_id, const uint8_t *data, uint8_t len, uint32_t rx_at_ms);

/**
 * @brief 下层发送确认上行（注册给 CanIf 的 IF 链路）
 * @param[in] tx_pdu_id 下层 TxPduId
 * @param[in] result    CanIf 的确认结果（原样透传）
 */
void LsduR_TxConfirmation(canif_pdu_id_t tx_pdu_id, hal_status_t result);

/**
 * @brief 取统计快照
 * @param[out] out 输出（NULL 时不做任何事）
 */
void LsduR_GetStats(lsdur_stats_t *out);

#ifdef __cplusplus
}
#endif

#endif /* LSDUR_H */
