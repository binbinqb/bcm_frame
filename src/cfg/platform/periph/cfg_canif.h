/**
 * @file    cfg_canif.h
 * @brief   CanIf 的硬件对象（HRH）与 PDU 映射表（**纯数据，零逻辑**）
 *
 * @details 本表回答三个问题：
 *          1. **收**：哪个 `(控制器, RX 邮箱)` 属于哪个 HRH（硬件接收对象）；
 *          2. **滤**：该 HRH 名下哪些 RxPdu 命中（IDE + ID/掩码 + DLC）；
 *          3. **发**：TxPduId → (控制器, CAN ID, IDE, DLC, 缓冲深度)。
 *
 * @note 参考 HaloOS CanIf 的 HRH 与 PDU 模型。配置表由 cfg_tool 生成。
 *       开发板回显配置与 F2 配置互斥，均不改变常规配置的 PDU 编号。
 *
 * @author  binbina
 * @version V2.5.0
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | V2.2.0 | 2026-10-28 | binbina | `CFG_CANIF_TX_PDU_NUM` 3U→6U（新增 0x623~0x625 制造常态积压） |
 * | V2.4.0 | 2026-11-03 | binbina | 诊断 ID 改 29 位规范值；功能寻址响应复用物理数据通道，TX 10U→9U（12U→11U） |
 * | V2.1.0 | 2026-10-28 | binbina | `CFG_CANIF_TX_PDU_NUM` 2U→3U，注释写明"必须与 `s_tx[]` 元素数精确相等"及漏改后果（后面的条目被静默丢掉）；`_Static_assert` 依赖 C11 关键字，IAR/MSVC 均支持，与 `cfg_irq.c` 的既有用法一致 |
 * | 1.0.0 | 2026-10-27 | binbina | 首版：2 发 2 收台架最小集，含 pending 策略 |
 * | 1.1.0 | 2026-10-27 | binbina | 按 HaloOS 模型改正：去掉 pending 覆盖策略 → 每 PDU 定长 FIFO，满则显式拒绝 |
 * | V2.0.0 | 2026-10-27 | binbina | 引入 HRH（`controller + mb`）作为接收过滤的归属对象；RxPdu 不再各自带控制器，改由所属 HRH 决定；RxPdu 用"平表 + 区间"，RxPduId 全局唯一且无需在配置里抄下标 |
 * | V2.0.1 | 2026-10-27 | binbina | 版本号对齐编码规范 8.5（V 前缀）；内容未变 —— 评审 f6eefb9 指出的规范项 |
 * | V2.3.0 | 2026-11-01 | binbina | 新增 CAN0 TP 链路：10 TX、4 RX、4 HRH |
 * | V2.3.1 | 2026-11-03 | binbina | 双网 EVK 测试配置与装配 |
 * | V2.5.0 | 2026-12-15 | binbina | 隔离 EVK 双路回显配置，保留默认与 F2 编号 |
 *
 * @ingroup cfg_canif
 */
#ifndef CFG_CANIF_H
#define CFG_CANIF_H

#include "canif.h"     /* canif_link_t + hal_can_id_type_t —— 配置描述的是 CanIf，故引用它的合同头 */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup cfg_canif CanIf 配置表
 * @brief HRH / TxPduId / RxPduId ↔ 物理报文 的唯一对应关系
 * @{
 */

/** @brief HRH 条目数上限（= 数组维度） */
#if defined(BCM_CANIF_EVK) && defined(BCM_F2_TEST_ROUTES)
#error "Select one CAN test configuration"
#endif

#if defined(BCM_F2_TEST_ROUTES) || defined(BCM_CANIF_EVK)
#define CFG_CANIF_HRH_NUM       6U
#else
#define CFG_CANIF_HRH_NUM       4U
#endif
/** @brief 发送 PDU 条目数
 *  @warning 必须与 `cfg_canif.c` 的 `s_tx[]` 元素数**精确相等**：
 *           CanIf 按本宏遍历表，宏小于实际元素数时**后面的条目被静默忽略**
 *           （现象是"配了但发不出去"，与"没配"完全一样）。
 *           同批已加 `_Static_assert` 守住（见 cfg_canif.c 末尾）。 */
#if defined(BCM_CANIF_EVK)
#define CFG_CANIF_TX_PDU_NUM    12U
#elif defined(BCM_F2_TEST_ROUTES)
#define CFG_CANIF_TX_PDU_NUM    11U
#else
#define CFG_CANIF_TX_PDU_NUM    9U
#endif
/** @brief 接收 PDU 条目数（各 HRH 共用同一张表，按 HRH 分段） */
#if defined(BCM_F2_TEST_ROUTES) || defined(BCM_CANIF_EVK)
#define CFG_CANIF_RX_PDU_NUM    6U
#else
#define CFG_CANIF_RX_PDU_NUM    4U
#endif
/** @brief 单个 TX PDU 的缓冲深度上限（静态数组维度，按表项取用） */
#define CFG_CANIF_TX_BUF_MAX    4U

/* 链路枚举 @ref canif_link_t 定义在 canif.h —— 配置表只引用，不重复定义。
 * 理由：同一个概念两处定义，早晚会有一处漏改（且 C 不会报错，只会静默走错分支）。 */

/** @brief 一个发送 PDU 的静态属性 */
typedef struct {
    uint32_t          id;         /**< CAN ID（11 位或 29 位，与 @ref id_type 对应） */
    hal_can_id_type_t id_type;    /**< 标准帧 / 扩展帧（**不按 ID 数值推断**） */
    uint8_t           controller; /**< 物理控制器实例号（0..hal_can_get_ch_count()-1） */
    uint8_t           dlc;        /**< 固定数据长度 0..8；`CanIf_Transmit` 要求长度**恰好相等** */
    /** @brief 发送缓冲深度（0 = 不缓冲）
     *  @details 硬件邮箱全忙时，多余请求进入本 PDU 的 FIFO；**满了显式拒绝**
     *           （`HAL_ERR_CAN_TX_FULL`），不静默丢弃、也不覆盖旧值。
     *           深度依据"同时到点数 − 可用邮箱数"：周期量取 4；事件/控制量取 1
     *           （宁可不发，也不能把两条命令合并成一条）。 */
    uint8_t           buf_depth;
    canif_link_t      link;       /**< 确认上抛给哪条链路（Com / CanTp / CanNm） */
} cfg_canif_tx_pdu_t;

/** @brief 一个接收 PDU 的过滤与去向（**所属 HRH 决定控制器与邮箱**） */
typedef struct {
    uint32_t          id;         /**< 匹配 ID（与 @ref mask 按位与后比较） */
    /** @brief ID 掩码
     *  @details 标准帧用 `0x7FF`、扩展帧用 `0x1FFFFFFF` 表示**精确匹配**；
     *           更小的掩码即按高位分组（如 J1939 按 PGN 过滤）。
     *  @warning 掩码必须与 @ref id_type 匹配：给扩展帧写 `0x7FF` 会把
     *           "低 11 位相同"的所有扩展帧都放进来 —— 那是**滤不住**，不是"更宽松"。 */
    uint32_t          mask;
    hal_can_id_type_t id_type;    /**< 只匹配同 IDE 的帧（标准帧表项收不到扩展帧） */
    uint8_t           dlc;        /**< 期望 DLC（0..8）；**不等于**它的帧按长度不符丢弃并计数 */
    canif_link_t      link;       /**< 命中后交给哪个上层链路 */
} cfg_canif_rx_pdu_t;

/**
 * @brief 硬件接收对象（HRH = Hardware Receive Handle）
 *
 * @details 一个 HRH 对应**一个物理接收邮箱**（`controller` + `mb`）。
 *          HAL 的接收事件里 `mb` 是"本控制器内的邮箱号"，跨控制器会重复，
 *          故 HRH 的键必须是二元组 —— 只写 mb 会把两路报文混成一路。
 *
 * @note  `sw_filter == 0` 表示该邮箱上的帧**不再按 ID 过滤**（硬件已滤好），
 *        直接交给本 HRH 的第一个 RxPdu；这对应 HaloOS 的 `hrh_type == FULL`
 *        或 `hrh_sw_filter == FALSE`。
 */
typedef struct {
    uint8_t controller; /**< 控制器实例号 */
    uint8_t mb;         /**< 硬件 RX 邮箱号（HAL 事件里的 `mb`） */
    uint8_t sw_filter;  /**< 1 = 按 PDU 表软过滤；0 = 全收（落点为 @ref rx_first 那条） */
    /** @brief 本 HRH 在**全局 RxPdu 平表**中的起始下标
     *  @details 全局 RxPduId = `rx_first + j`（j = 本 HRH 内的序号）。
     *           用"平表 + 区间"而不是每个 HRH 各挂一张子表，是为了让
     *           **RxPduId 全局唯一且不需要在配置里再抄一遍下标** ——
     *           抄一遍就必然有一天两边不一致（C 不会报错）。 */
    uint8_t rx_first;
    uint8_t rx_num;     /**< 本 HRH 的 RxPdu 条数（≥ 1） */
} cfg_canif_hrh_t;

/** @brief CanIf 的全部静态配置（由板级表提供，CanIf 只读） */
typedef struct {
    const cfg_canif_hrh_t     *hrh;      /**< HRH 表（长度 == CFG_CANIF_HRH_NUM） */
    const cfg_canif_rx_pdu_t  *rx;       /**< RxPdu **平表**（长度 == CFG_CANIF_RX_PDU_NUM） */
    const cfg_canif_tx_pdu_t  *tx;       /**< 发送 PDU 表（长度 == CFG_CANIF_TX_PDU_NUM） */
} cfg_canif_t;

/** @brief 板级 CanIf 配置实例（定义在 `cfg_canif.c`） */
extern const cfg_canif_t cfg_canif;

/** @} */ /* end of defgroup cfg_canif */

#ifdef __cplusplus
}
#endif

#endif /* CFG_CANIF_H */
