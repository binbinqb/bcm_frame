/**
 * @file    canif.h
 * @brief   CAN 接口层（CanIf）—— 上层唯一收发出口，PDU 粒度 + 令牌确认
 *
 * @details CanIf 是 `hal_can` 之上、各上层链路（Com / CanTp / CanNm）之下的**唯一桥**。
 *          本版（M1）做四件事，每件都配一条明确的不做：
 *
 * | 做 | 不做 |
 * |---|---|
 * | 把 `TxPduId` 翻译成 (控制器, ID, IDE, 长度) 并投递 | 不组装报文内容（Com/Binding 的事） |
 * | 按 HRH（控制器+邮箱）→ RxPdu（IDE + ID/掩码 + DLC）软过滤后路由 | 不解析 DBC 信号 |
 * | 维护每 PDU 的 `IN_FLIGHT` 与 FIFO 缓冲、令牌确认 | 不做周期调度、不做"最新值覆盖"（Com 的事） |
 * | 统计受理/直投/入队/拒绝/确认/失败/取消/迟到 | 不做恢复策略（CanSm，T18） |
 *
 * @section CANIF_TOKEN 为什么确认必须按令牌匹配，不按 CAN ID
 * 同一 ID 的两个请求可能同时在途（两个控制器、或同一控制器两个邮箱），
 * 仅凭 CAN ID 分不开；更要命的是**迟到确认** —— 上一次超时/取消的请求在之后才回报，
 * 若按 ID 匹配，这次回报会被算到**新请求**头上，表现为"新请求秒成功、实际根本没发出去"。
 * ⇒ 本层给每个在途请求发一个非 0 令牌（`0` 保留给不跟踪的 `hal_can_send`），
 *   `hal_can_send_tracked()` 原样回传；匹配不到的一律记 `tx_stale_token`，
 *   **不动任何 PDU 状态**。
 *
 * @section CANIF_BUF 为什么每 PDU 一个 FIFO，而不是全局单队列
 * 全局队列会把互不相关的报文耦合在一起：一条诊断请求排在 7 条周期帧之后，
 * 它的时延由别人的周期决定。按 PDU 分环的结果是"每条流只受自己影响"，
 * 代价是静态 RAM（`深度 × 9 B`）。
 * **队列满返回 `HAL_ERR_CAN_TX_FULL`，不静默丢弃、不覆盖旧值** ——
 * 覆盖语义属于 Com（I-PDU 最新值），CanIf 不该知道某条报文是不是周期报文。
 *
 * @section CANIF_OWNER 并发与所有权
 * - `Init / Transmit / MainFunction / RxIndication / TxConfirmation` **全部在任务上下文**，
 *   无 ISR 参与（HAL 的收发回调本来就在 `poll()` 里触发）。
 * - **单所有者**：同一时刻只允许一个任务调用本层。ISR 不调用本层任何函数。
 * - 上层回调里**允许**调 @ref CanIf_Transmit（同上下文），**不允许**调 @ref CanIf_Init。
 *
 * @note    本头零 cfg 依赖：配置表结构见 `cfg_canif.h`，由 `CanIf_Init` 传入。
 * @warning @ref CanIf_RxIndication 的帧指针**只在回调期间有效**（HAL 借用语义），
 *          转给上层链路时同样是借用 —— 要留必须自己复制。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-27 | binbina | 首版（T05/T07）：PDU 粒度收发 + 令牌确认 + 每 PDU FIFO + HRH 过滤 |
 * | V1.1.0 | 2026-10-27 | binbina | 评审 F6 修复：①清队/离线**逐条**回调 CANCELLED（每个受理请求恰好一个终态）；②排队条目记启动世代，跨停机的陈旧请求在投递前丢弃（`tx_dropped_stale`），不再依赖"下次发帧碰到 NOT_READY"；③命令解析在乘加前判溢出；④link 枚举按原生类型判范围（32 位枚举下先截 uint8_t 会越界） |
 * | V1.2.0 | 2026-12-15 | binbina | 增加逐通道启停与 PDU 收发权限接口，补充统计 |
 *
 * @ingroup canif
 */
#ifndef CANIF_H
#define CANIF_H

#include <stdint.h>

#include "hal_comm.h"   /* hal_status_t / 错误码 */
#include "hal_can.h"    /* hal_can_rx_event_t / hal_can_id_type_t / HAL_CAN_MAX_DLC */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup canif CAN 接口层
 * @brief hal_can 之上、上层链路之下的数据面枢纽
 * @{
 */

/** @brief PDU 下标类型（TxPduId / RxPduId 共用；取值 < 配置表条目数） */
typedef uint8_t canif_pdu_id_t;

typedef enum {
    CANIF_OFFLINE = 0,
    CANIF_RX_ONLY,
    CANIF_TX_ONLY,
    CANIF_ONLINE
} canif_pdu_mode_t;

typedef enum {
    CANIF_STOPPED = 0,
    CANIF_STARTED
} canif_controller_mode_t;

/**
 * @brief 主循环调用，controller 为已配置通道号。Init 后默认 ONLINE。
 *        禁发时逐条取消软件排队请求，已提交硬件的请求等待真实终态。
 * @return 成功 HAL_OK，未初始化 NOT_INIT，非法通道或模式 PARAM，切换重入 BUSY。
 */
hal_status_t CanIf_SetPduMode(uint8_t controller, canif_pdu_mode_t mode);

/** @brief 主循环查询有效通道收发权限。输出非空，失败不写，错误同 SetPduMode。 */
hal_status_t CanIf_GetPduMode(uint8_t controller, canif_pdu_mode_t *mode);

/**
 * @brief 主循环启停有效通道。停止时取消软件队列，保留收发权限配置。
 * @return 参数、初始化与重入错误同 SetPduMode，硬件启停错误原样返回。
 */
hal_status_t CanIf_SetControllerMode(uint8_t controller, canif_controller_mode_t mode);

/** @brief 主循环查询实际启停状态。输出非空，失败不写，错误同 SetPduMode。 */
hal_status_t CanIf_GetControllerMode(uint8_t controller, canif_controller_mode_t *mode);


/**
 * @brief 接收帧的上层去向
 * @details 首版没有 PduR，故"链路"直接映射到一个已注册的回调。
 *          T09 接 PduR 时，这张枚举变成"路由组"，过滤表结构不变。
 */
typedef enum {
    CANIF_LINK_NONE = 0,   /**< 不路由（显式丢弃，仅计数） */
    CANIF_LINK_IF   = 1,   /**< 普通 I-PDU → Com（M2） */
    CANIF_LINK_TP   = 2,   /**< 诊断传输 → CanTp（M3） */
    CANIF_LINK_NM   = 3,   /**< 网络管理 → CanNm（M4） */
    CANIF_LINK_NUM
} canif_link_t;

/** @brief 单个 TX PDU 的发送状态 */
typedef enum {
    CANIF_TX_IDLE = 0,     /**< 无在途、无排队 */
    CANIF_TX_IN_FLIGHT = 1,/**< 已交给驱动，等确认（令牌有效） */
    CANIF_TX_QUEUED = 2,   /**< 未在途，但有请求排在 FIFO 里 */
} canif_tx_state_t;

/** @brief CanIf 诊断统计（**每个计数都要有消费者**：`canif stat` / 将来的 Dem） */
typedef struct {
    uint32_t tx_accepted;      /**< 受理总次数（含直投与入队） */
    uint32_t tx_direct;        /**< 直接投递给驱动的次数 */
    uint32_t tx_buffered;      /**< 成功进入 FIFO 的总次数 */
    uint32_t tx_rejected;      /**< FIFO 满被拒绝的次数（**>0 说明深度不足或总线堵了**） */
    uint32_t tx_confirmed;     /**< 收到成功确认的次数（已上总线且有 ACK） */
    uint32_t tx_failed;        /**< 收到失败确认的次数（驱动超时） */
    uint32_t tx_cancelled;     /**< 因 stop/deinit 被取消的次数（结果未知） */
    uint32_t tx_stale_token;   /**< 匹配不到在途请求的确认（**迟到/串号**；>0 要查） */
    uint32_t tx_id_mismatch;   /**< 令牌对上了但 ID 与表不符（配置漂移或串号） */
    uint32_t tx_untracked;     /**< 令牌为 0 的确认（来自 `hal_can_send`，本层不跟踪） */
    /** @brief 因"控制器不可用"被丢弃的排队帧数（未启动 / bus-off / 参数错）
     *  @details 这类帧没有在途请求，**收不到 `CANCELLED` 确认**，
     *           若留在队里就会在控制器恢复后被重放 —— 陈旧的控制命令比丢帧更危险。
     *           >0 说明"排队期间控制器掉过"，属可观测的异常，不是静默丢弃。
     *  @note   每一条被丢弃的排队帧**同时**计入 @ref tx_cancelled 并回调
     *          `HAL_ERR_CAN_CANCELLED`（合同：每个受理请求恰好一个终态）。
     *          两个计数回答的是不同问题：本项=为什么丢，`tx_cancelled`=终态是哪一类。 */
    uint32_t tx_dropped_offline;
    /** @brief 因"跨越停机"被丢弃的排队帧数（启动世代变化）
     *  @details 与 @ref tx_dropped_offline 的区别在于**发现方式**：本项不依赖
     *           本次投递真的失败，而是比对入队时与当前的控制器启动世代。见
     *           `CanIf_MainFunction` 的注释：只靠"下次发帧碰到 NOT_READY"会漏掉
     *           "stop→start 在两次 MainFunction 之间完成"的情形，那条陈旧请求
     *           会被当成正常帧发出去（评审 F6-02）。
     *  @note   同样逐条计入 @ref tx_cancelled 并回调取消。 */
    uint32_t tx_dropped_stale;
    uint32_t rx_offline;       /**< 收帧权限关闭时丢弃 */
    uint32_t rx_accepted;      /**< 命中并已路由的帧数 */
    uint32_t rx_no_hrh;        /**< 找不到 HRH 的帧（**邮箱没登记**：改滤波表没同步本表） */
    uint32_t rx_unmatched;     /**< HRH 存在但无 RxPdu 命中（ID/IDE/掩码不匹配） */
    uint32_t rx_bad_dlc;       /**< ID 命中但 DLC 不符 */
    uint32_t rx_no_link;       /**< 命中但该链路没注册回调 */
    uint8_t  tx_peak;          /**< FIFO 水位峰值（0..深度），用于判断深度是否合理 */
} canif_stats_t;

/**
 * @brief 接收链路回调（Com / CanTp / CanNm 各注册一个）
 * @param[in] rx_pdu_id 命中的 RxPdu 下标（全局，跨 HRH 唯一）
 * @param[in] data      数据指针（**借用**，回调返回即失效）
 * @param[in] len       数据长度（= 该 PDU 配置的 DLC）
 * @param[in] rx_at_ms  HAL 的 ISR 观测时刻（ms），不是本回调的执行时刻
 */
typedef void (*canif_rx_link_cb_t)(canif_pdu_id_t rx_pdu_id, const uint8_t *data,
                                   uint8_t len, uint32_t rx_at_ms);

/**
 * @brief 发送确认上抛回调（Com / CanTp / CanNm 各注册一个）
 * @param[in] tx_pdu_id 完成（或失败）的 TxPdu 下标
 * @param[in] result    @ref HAL_OK 已上总线且有 ACK；其余为失败/取消（见 diag 计数）
 * @note  **每个受理请求恰好回调一次**（确认/失败/取消三者互斥）；被拒绝的请求不回调。
 */
typedef void (*canif_tx_confirm_cb_t)(canif_pdu_id_t tx_pdu_id, hal_status_t result);

/**
 * @brief 初始化 CanIf：校验配置表、注册 HAL 的接收与确认入口（幂等）
 * @return 执行结果
 * @retval HAL_OK             成功（或重复调用）
 * @retval HAL_ERR_PARAM      配置非法：控制器越界 / ID 与 IDE 不符 / DLC > 8 /
 *                            掩码超出 IDE 范围 / 缓冲深度超上限 / 表指针为空
 * @retval HAL_ERR_BUSY       确认回调已被别人注册（HAL 只允许一个所有者）
 *
 * @note  **配置非法一律在初始化期拒绝**，不留到运行期：一张"能编过但某条永远发不出去"
 *        的表，比一个明确的错误码昂贵得多。
 * @note  本函数**不启动控制器**（那是 CanSm/装配的事）；控制器未 start 时
 *        `CanIf_Transmit` 返回 `HAL_ERR_NOT_READY`，不排队。
 * @note  配置从板级 `cfg_canif`（`src/cfg/platform/periph/`）读取，**不经参数传入**：
 *        这样公共头零 cfg 依赖，而主机用例可以自己定义一份 `cfg_canif` 链接进去
 *        （见 `scripts/tests/test_canif.py`）—— 测试与产品走同一条代码路径。
 */
hal_status_t CanIf_Init(void);

/**
 * @brief 发送一帧（上层唯一发送出口）
 * @param[in] tx_pdu_id 发送 PDU 下标
 * @param[in] data      数据指针（不得为 NULL，内容在函数内复制）
 * @param[in] len       长度，必须**恰好等于**配置的 DLC
 * @return 执行结果
 * @retval HAL_OK              已受理（含"已交驱动"与"已进 FIFO"两种，**不代表已上总线**）
 * @retval HAL_ERR_PARAM       下标越界 / 指针为空 / 长度不符
 * @retval HAL_ERR_NOT_READY   控制器未启动（不排队）
 * @retval HAL_ERR_CAN_BUS_OFF 控制器处于 bus-off（不排队）
 * @retval HAL_ERR_CAN_TX_FULL 驱动忙**且**该 PDU 的 FIFO 也满 → 真实失败，调用方可重试
 * @note  本函数**永不阻塞、永不等待**；失败返回**不会**产生该请求的确认。
 */
hal_status_t CanIf_Transmit(canif_pdu_id_t tx_pdu_id, const uint8_t *data, uint8_t len);

/**
 * @brief 接收入口 —— 由 `hal_can` 的 RX 回调直接调用
 * @param[in] event HAL 接收事件（控制器 + 邮箱 + 观测时刻 + 帧）
 * @note  处理顺序：找 HRH → 软过滤（IDE/ID/掩码）→ 长度校验 → 路由到链路。
 *        任一步失败都**只计数不分发**，且各步有独立计数（见 @ref canif_stats_t）。
 */
void CanIf_RxIndication(const hal_can_rx_event_t *event);

/**
 * @brief 发送确认入口 —— 由 `hal_can` 的确认回调直接调用（签名必须 4 参）
 * @param[in] controller 控制器实例号
 * @param[in] can_id     报文 ID（**仅作一致性核对**，不用于匹配）
 * @param[in] req_token  发送时给出的令牌（0 = 不跟踪，来自 `hal_can_send`）
 * @param[in] result     终态：HAL_OK / HAL_ERR_CAN_TX_FULL / HAL_ERR_CAN_CANCELLED
 * @note  匹配键 = **令牌**；`can_id` 只用来核对"令牌对上了但 ID 不符"（配置漂移/串号）。
 * @note  取消（`HAL_ERR_CAN_CANCELLED`）时**清空该 PDU 的 FIFO** ——
 *        停机后重放的陈旧控制命令比丢一条更危险。
 */
void CanIf_TxConfirmation(uint8_t controller, uint32_t can_id, uint32_t req_token,
                          hal_status_t result);

/**
 * @brief 周期任务：兜底排空各 PDU 的 FIFO（非阻塞、有界）
 * @note  快路径是"确认即补发"（@ref CanIf_TxConfirmation 内）；
 *        本函数是**兜底**：确认链中断时（如 bus-off 恢复后驱动不产生确认）
 *        积压仍能被送出。缺它会导致队列永久滞留。
 * @note  单次调用遍历全部 TX PDU，每个最多发起一次直接投递。
 */
void CanIf_MainFunction(void);

/**
 * @brief 注册某条链路的接收回调（重复注册同函数忽略）
 * @param[in] link 链路（@ref canif_link_t，`CANIF_LINK_NONE` 非法）
 * @param[in] cb   回调（不得为 NULL）
 * @retval HAL_OK          已注册或幂等
 * @retval HAL_ERR_PARAM   link 非法 / cb 为空
 * @retval HAL_ERR_BUSY    该链路已注册**另一个**回调（拒绝静默替换）
 */
hal_status_t CanIf_RegisterRxLink(canif_link_t link, canif_rx_link_cb_t cb);

/**
 * @brief 注册某条链路的发送确认回调（语义同 @ref CanIf_RegisterRxLink）
 * @param[in] link 链路
 * @param[in] cb   回调
 * @retval HAL_OK / HAL_ERR_PARAM / HAL_ERR_BUSY
 */
hal_status_t CanIf_RegisterTxConfirm(canif_link_t link, canif_tx_confirm_cb_t cb);

/**
 * @brief 读取统计快照（逐字段复制；本层无 ISR 写入，不需要临界区）
 * @param[out] out 输出（不得为 NULL）
 */
void CanIf_GetStats(canif_stats_t *out);

/** @brief 一个 TX PDU 的只读属性快照（给命令面/诊断用，避免上层 include cfg） */
typedef struct {
    uint32_t     id;         /**< CAN ID */
    uint8_t      id_type;    /**< hal_can_id_type_t 取值 */
    uint8_t      controller; /**< 控制器实例号 */
    uint8_t      dlc;        /**< 固定长度 */
    uint8_t      buf_depth;  /**< 缓冲深度（0 = 不缓冲） */
    canif_link_t link;       /**< 确认上抛的链路 */
} canif_tx_info_t;

/** @brief TX PDU 总数（= 配置表条目数） */
uint8_t CanIf_GetTxCount(void);

/**
 * @brief 读取某 TX PDU 的静态属性
 * @param[in]  tx_pdu_id 下标
 * @param[out] out       输出（不得为 NULL）
 * @retval HAL_OK / @ref HAL_ERR_PARAM
 */
hal_status_t CanIf_GetTxInfo(canif_pdu_id_t tx_pdu_id, canif_tx_info_t *out);

/**
 * @brief 查询某 TX PDU 的运行状态（供 `canif list` 与诊断）
 * @param[in]  tx_pdu_id 下标
 * @param[out] state     状态（可为 NULL）
 * @param[out] queued    FIFO 当前条数（可为 NULL）
 * @retval HAL_OK        查询成功
 * @retval HAL_ERR_PARAM 下标越界
 */
hal_status_t CanIf_GetTxState(canif_pdu_id_t tx_pdu_id, canif_tx_state_t *state,
                              uint8_t *queued);

/** @} */ /* end of defgroup canif */

#ifdef __cplusplus
}
#endif

#endif /* CANIF_H */
