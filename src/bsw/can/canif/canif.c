/**
 * @file    canif.c
 * @brief   CanIf 实现 —— HRH 过滤 + 每 PDU lwrb FIFO + 令牌确认
 *
 * @details 结构对照 `H:/HaloOS/vcos_components_communication/net_dev/canif/src/canif.c`
 *          （AUTOSAR CanIf，Apache-2.0），按本项目合同裁掉 PN/trcv/memmap/SchM/Det/多核，
 *          并把"驱动直接给 PduId"换成"驱动给 token、本层映射回 PduId"。
 *
 * @section CANIF_C_FLOW 三条主流程
 * @code
 * 发送：CanIf_Transmit(id,data,len)
 *         ├─ 已 IN_FLIGHT 或有排队 → 入 FIFO（满 → HAL_ERR_CAN_TX_FULL）
 *         └─ 空闲 → 直接投递 → 成功则 IN_FLIGHT；驱动忙则入 FIFO
 * 确认：CanIf_TxConfirmation(ctrl,id,token,result)   ← hal_can 的确认钩子
 *         ├─ token==0                → 不跟踪（来自 hal_can_send）→ 只计数
 *         ├─ 找不到在途 token        → 迟到/串号 → 只计数，**不动任何状态**
 *         └─ 命中 → 终态计数 → 上抛链路 → 若 FIFO 有货则补发（"确认即补发"）
 * 接收：CanIf_RxIndication(event)                     ← hal_can 的接收回调
 *         (controller,mb) → HRH → 软过滤(IDE/ID/掩码) → DLC → 路由到链路
 * @endcode
 *
 * @section CANIF_C_LWRB 为什么 TX FIFO 用 lwrb，而不是自己写环
 * 1. **少一类自己写的环**：本项目已经两次栽在环形缓冲的边界上（UART 的 H02、
 *    CAN 接收的 T02），两次都是"满/空判定 + 部分写入"。lwrb 把这两件事做对了，
 *    再手写一份只是再造一个待审计对象。
 * 2. **条目不可撕裂**：lwrb 是**字节流**，`lwrb_write` 空间不足会**部分写入**。
 *    故入队前必须 `lwrb_get_free() >= sizeof(条目)` —— 与 HAL 的
 *    `can_rx_event_push()` 同一条纪律（那里注明了原因，此处不重复）。
 * 3. **`lwrb_skip` 在这是合法的，与 H02 不是一回事**：
 *    H02 的问题是 **ISR** 去改读指针，破坏 SPSC；本层队列只有**任务上下文一个消费者**
 *    （`CanIf_Transmit` / `CanIf_TxConfirmation` / `CanIf_MainFunction` 由同一任务串行调用），
 *    `peek` 与 `skip` 同上下文，不存在并发消费者。
 *    ⚠ 若将来允许 ISR 消费或第二个任务发帧，**必须**改回"read + 副本"或加锁。
 *
 * @section CANIF_C_OWNER 并发
 *          全部入口都在**任务上下文**（HAL 回调由 `poll()` 在任务里触发），
 *          且要求**单所有者**调用 ⇒ 本文件**不加临界区**。
 *
 * @author  binbina
 * @version V1.4.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | 1.0.0  | 2026-10-27 | binbina | 首版（T05/T07）：HRH 过滤、每 PDU 手写环 FIFO、令牌确认、统计 |
 * | 1.1.0  | 2026-10-27 | binbina | TX FIFO 改**每 PDU 一个 lwrb 实例**（去手写环）；入队前预判整条空间；说明 `lwrb_skip` 在本层的合法前提 |
 * | V1.2.0 | 2026-10-27 | binbina | 评审 F6 修复：①清队/离线**逐条**回调 CANCELLED（每个受理请求恰好一个终态，取代 `lwrb_reset` 静默抹除）；②排队条目记控制器启动世代，跨停机的陈旧请求在投递前丢弃（`tx_dropped_stale`），不再只靠"下次发帧碰到 NOT_READY"；③link 枚举按原生类型判范围，32 位枚举下先截 `uint8_t` 会越界 |
 * | V1.2.1 | 2026-10-28 | binbina | 评审 RC 修复：①`canif_tx_flush` 清陈旧段后**重判在途**（取消回调可重入 `CanIf_Transmit`，否则覆盖在途令牌、丢终态）；②`CanIf_Transmit` 准入判定提前到分叉之前（`canif_ctrl_ready`：未初始化/未启动/Bus-Off），队列非空不再是绕过控制器的入口 |
 * | V1.3.0 | 2026-11-02 | binbina | 接入 Det：**首次**发送失败记一条（持续故障会刷屏），后续次数仍由 tx_failed 统计 |
 * | V1.3.1 | 2026-11-03 | binbina | `CanIf_Init` 拒绝 **RxPdu 掩码为 0**：`(id & 0) == (r->id & 0)` 恒真，该表项会匹配一切并**静默遮蔽后续表项**。"全收"的正确表达是 `hrh->sw_filter = 0`。同时把两张表同名 `mask` 的相反含义写进注释（`cfg_can` 硬件掩码 0=全收 / `cfg_canif` 软件掩码 0=匹配一切）—— 混用不报错，只会变成"所有报文都进第一条 PDU" |
 * | V1.4.0 | 2026-12-15 | binbina | 增加逐路启停与收发权限，校验 HRH，补齐排队计数与失败终态 |
 *
 * @ingroup canif
 */

#include "canif.h"
#include "det.h"             /* Det_ReportError —— 首次发送失败留一条记录 */
#include "periph/cfg_canif.h"
#include "periph/cfg_can.h"
#include "lwrb.h"

#include <string.h>

/* ================================================================
 * 运行期状态
 * ================================================================ */

/** @brief FIFO 里的一帧（长度 + 数据 + 入队时的启动世代；**不含 ID**，ID 由所属 PDU 决定） */
typedef struct {
    /** @brief 入队时的控制器启动世代（见 `hal_can_get_start_gen`）
     *  @details 只用来判断"这条请求是否跨越了停机"。投递前比对，不同即丢弃并回调取消 ——
     *           否则 stop→start 之间没有 MainFunction 时，那条陈旧请求会被正常发出去
     *           （评审 F6-02：只靠"下次发帧碰到 NOT_READY"会漏掉这种时序）。 */
    uint32_t gen;
    uint8_t  len;                      /**< 数据长度（入队时已校验 == 配置 DLC） */
    uint8_t  data[HAL_CAN_MAX_DLC];    /**< 数据载荷 */
} canif_buf_slot_t;

/** @brief 单个条目的字节数（lwrb 是字节流，必须按整条读写）
 *  @note  用 `sizeof` 而不是 `1 + DLC`：加了 `gen` 之后手写的字节数一旦忘了同步，
 *         入队与出队的步长就不一致，取出来的"帧"会是错位的字节。 */
#define CANIF_TX_SLOT_BYTES   ((lwrb_sz_t)sizeof(canif_buf_slot_t))

/* 填充上限检查：`uint32_t` 要 4 字节对齐，故 13 字段排出来是 16。
 * 允许 ≤3 字节填充 —— 再多就说明字段排布变了（有人加了字段），
 * 此时必须回头确认 `s_tx_store` 的维度仍然够（它用 sizeof 自动跟随，不会错位，
 * 但 RAM 占用会变）。 */
typedef char canif_slot_size_check[
    (sizeof(canif_buf_slot_t) <= (4U + 1U + HAL_CAN_MAX_DLC + 3U)) ? 1 : -1];

/** @brief 单个 TX PDU 的运行期状态 */
typedef struct {
    lwrb_t   rb;        /**< FIFO（容量 = 配置深度 × 条目字节，init 时按 PDU 定制） */
    uint8_t  in_flight; /**< 1 = 已交给驱动、等确认；此时 token 有效 */
    uint32_t token;     /**< 在途请求的令牌（in_flight==1 时有效） */
} canif_tx_rt_t;

static canif_tx_rt_t         s_tx[CFG_CANIF_TX_PDU_NUM];
/** @brief FIFO 存储：每个 PDU 一块，按最大深度预留；`+1` 是 lwrb 的保留字节 */
static uint8_t s_tx_store[CFG_CANIF_TX_PDU_NUM]
                         [CFG_CANIF_TX_BUF_MAX * CANIF_TX_SLOT_BYTES + 1U];
static canif_rx_link_cb_t    s_rx_link[CANIF_LINK_NUM];
static canif_tx_confirm_cb_t s_tx_link[CANIF_LINK_NUM];
static canif_stats_t         s_stats;
static uint32_t              s_token_seq;   /**< 令牌发号器（任务上下文单写者） */
static uint8_t               s_inited;

/* ================================================================
 * 内部辅助
 * ================================================================ */

static canif_pdu_mode_t s_mode[CFG_CAN_COUNT];
static bool s_switching[CFG_CAN_COUNT];

static bool canif_tx_enabled(uint8_t ch)
{
    return (!s_switching[ch]) && ((s_mode[ch] == CANIF_ONLINE) || (s_mode[ch] == CANIF_TX_ONLY));
}

/**
 * @brief 发一个新令牌（非 0）
 * @return 令牌；`0` 是 `hal_can_send` 的"不跟踪"保留值，故跳过
 * @note  32 位回绕后理论上会与极早的令牌重复（约 42 亿次发送），对本项目不可达；
 *        即便重复，匹配条件是 `in_flight && token 相等`，早已结束的请求不会被误命中。
 */
static uint32_t canif_next_token(void)
{
    s_token_seq++;
    if (s_token_seq == 0U) {
        s_token_seq = 1U;
    }
    return s_token_seq;
}

/**
 * @brief link 枚举是否可安全用作数组下标
 * @param[in] link       待检查值
 * @param[in] allow_none 是否允许 @ref CANIF_LINK_NONE（配置里的"不路由"）
 * @return true = 合法
 *
 * @details ★ **不能先转 `uint8_t` 再比上界**：32 位枚举 ABI 下
 *          `(canif_link_t)257` 截断成 1 能通过检查，而随后的数组下标仍用 257 ——
 *          越界读写（评审 F6-04 用 MSVC 复现：`CanIf_RegisterTxConfirm((canif_link_t)257, cb)`
 *          返回 HAL_OK）。必须按**原生类型**判范围，负值一并拒绝。
 * @note    IAR 默认短枚举（sizeof==1）时 257 在赋值处已被截断，本函数看不出问题，
 *          但那种 ABI 下也索引不到 257 —— 两种 ABI 都不会越界。
 */
static bool canif_link_usable(canif_link_t link, bool allow_none)
{
    int32_t v = (int32_t)link;

    if ((v < 0) || (v >= (int32_t)CANIF_LINK_NUM)) {
        return false;
    }
    if ((!allow_none) && (link == CANIF_LINK_NONE)) {
        return false;
    }
    return true;
}

/** @brief ID 是否在该 IDE 的合法范围内 */
static uint8_t canif_id_ok(uint32_t id, hal_can_id_type_t type)
{
    if (type == HAL_CAN_ID_STD) {
        return (id <= HAL_CAN_ID_MAX_STD) ? 1U : 0U;
    }
    if (type == HAL_CAN_ID_EXT) {
        return (id <= HAL_CAN_ID_MAX_EXT) ? 1U : 0U;
    }
    return 0U;
}

/** @brief 该 IDE 的 ID 掩码上限（掩码超过它就是"滤不住"，不是"更宽松"） */
static uint32_t canif_id_mask_limit(hal_can_id_type_t type)
{
    return (type == HAL_CAN_ID_STD) ? (uint32_t)HAL_CAN_ID_MAX_STD
                                    : (uint32_t)HAL_CAN_ID_MAX_EXT;
}

/**
 * @brief 该控制器当前的启动世代（无该实例时返回 0）
 * @param[in] controller 控制器实例号
 * @return `hal_can_get_start_gen()` 的值；控制器未配置时为 0（与"从未启动"同值，
 *         无害：此时 `CanIf_Transmit` 本来就会因 NOT_READY 被拒）
 */
static uint32_t canif_ctrl_gen(uint8_t controller)
{
    return hal_can_get_start_gen(hal_can_get_ch(controller));
}

/** @brief 队内条数（字节数 ÷ 条目字节数） */
static uint8_t canif_buf_count(canif_pdu_id_t id)
{
    return (uint8_t)(lwrb_get_full(&s_tx[id].rb) / CANIF_TX_SLOT_BYTES);
}

/** @brief 清空某 PDU 的 FIFO（不动 in_flight/token） */
static void canif_buf_clear(canif_pdu_id_t id)
{
    lwrb_reset(&s_tx[id].rb);
}

/**
 * @brief 入队（满则拒绝）
 * @return 1 = 已入队；0 = 容量为 0 或已满
 * @note  **先判整条空间再写**：`lwrb_write` 空间不足会部分写入，
 *        直接写会把一条帧截断在环里，之后取出来的全是错数据。
 * @note  **不覆盖旧值**：覆盖语义属 Com（最新值），CanIf 不该知道报文是不是周期量。
 */
static uint8_t canif_buf_push(canif_pdu_id_t id, const uint8_t *data, uint8_t len)
{
    canif_buf_slot_t slot;

    if (lwrb_get_free(&s_tx[id].rb) < CANIF_TX_SLOT_BYTES) {
        return 0U;
    }
    /* ★ 记下入队时的启动世代：投递前比对，跨越停机的条目必须丢弃（F6-02） */
    slot.gen = canif_ctrl_gen(cfg_canif.tx[id].controller);
    slot.len = len;
    (void)memcpy(slot.data, data, len);
    if (lwrb_write(&s_tx[id].rb, &slot, CANIF_TX_SLOT_BYTES) != CANIF_TX_SLOT_BYTES) {
        return 0U;      /* 理论上不会发生（单消费者独占写指针），保守按失败处理 */
    }
    if (canif_buf_count(id) > s_stats.tx_peak) {
        s_stats.tx_peak = canif_buf_count(id);
    }
    return 1U;
}

/**
 * @brief 看一眼队首（不出队）
 * @return 1 = 取到完整一条；0 = 队列空
 * @note  "先看→投递→成功才出队"的顺序不能反：先出队再投递失败，这一帧就静默丢了。
 */
static uint8_t canif_buf_peek(canif_pdu_id_t id, canif_buf_slot_t *slot)
{
    return (lwrb_peek(&s_tx[id].rb, 0U, slot, CANIF_TX_SLOT_BYTES) == CANIF_TX_SLOT_BYTES)
               ? 1U : 0U;
}

/** @brief 丢弃队首（调用方已确认投递成功或要取消） */
static void canif_buf_drop_head(canif_pdu_id_t id)
{
    (void)lwrb_skip(&s_tx[id].rb, CANIF_TX_SLOT_BYTES);
}

/**
 * @brief 把某 PDU 的一个终态上抛给它的确认链路
 * @param[in] id     发送 PDU 下标
 * @param[in] result 终态（HAL_OK / HAL_ERR_CAN_CANCELLED / 其它失败码）
 * @note  链路未注册时**不上抛也不计错**：M1 阶段没有 Com，属正常配置状态；
 *        要观测"配置了链路却没注册"请看 RX 侧的 `rx_no_link`（那里有计数）。
 */
static void canif_tx_indicate(canif_pdu_id_t id, hal_status_t result)
{
    canif_tx_confirm_cb_t cb = s_tx_link[cfg_canif.tx[id].link];

    if (cb != NULL) {
        cb(id, result);
    }
}

/**
 * @brief 逐条终结队列里的**全部**请求（每一条都回调取消）
 *
 * @details 这些条目没有在途请求，因此永远等不到驱动侧发来的 `CANCELLED`。
 *          若直接 `lwrb_reset` 抹掉，上层收到的只有"受理成功"，终态永远不来 ——
 *          违反 `canif.h` 的"每个受理请求恰好一个终态"（评审 F6-01）。
 *
 * @note  回调**允许重入** @ref CanIf_Transmit。这里先取条数快照，只处理这么多条：
 *        回调里新入队的请求不能被这一轮顺手清掉。
 * @param[in] id 发送 PDU 下标
 * @return 实际终结的条数
 */
static uint8_t canif_buf_cancel_all(canif_pdu_id_t id)
{
    canif_buf_slot_t slot;
    uint8_t n = canif_buf_count(id);
    uint8_t i;

    for (i = 0U; i < n; i++) {
        if (canif_buf_peek(id, &slot) == 0U) {
            break;
        }
        canif_buf_drop_head(id);
        s_stats.tx_cancelled++;
        canif_tx_indicate(id, HAL_ERR_CAN_CANCELLED);
    }
    return i;
}

/**
 * @brief 逐条终结队列里"跨越过停机"的请求（世代不符）
 *
 * @details 只从队首清到第一个**本世代**条目为止：FIFO 里旧条目一定在前，
 *          后面的都比它新。这样即便回调重入入队了新请求，也不会被误清。
 * @note  判据来自 `hal_can_get_start_gen()`，**不依赖本次投递是否失败** ——
 *        这正是它与 `canif_tx_flush` 里"离线丢队"分支的区别（评审 F6-02）。
 * @param[in] id      发送 PDU 下标
 * @param[in] cur_gen 当前启动世代
 * @return 实际终结的条数
 */
static uint8_t canif_buf_cancel_stale(canif_pdu_id_t id, uint32_t cur_gen)
{
    canif_buf_slot_t slot;
    uint8_t n = canif_buf_count(id);
    uint8_t i;

    for (i = 0U; i < n; i++) {
        if (canif_buf_peek(id, &slot) == 0U) {
            break;
        }
        if (slot.gen == cur_gen) {
            break;              /* 队首已是本世代：后面更新，不用再看 */
        }
        canif_buf_drop_head(id);
        s_stats.tx_cancelled++;
        s_stats.tx_dropped_stale++;
        canif_tx_indicate(id, HAL_ERR_CAN_CANCELLED);
    }
    return i;
}

/**
 * @brief 直接投递一帧给驱动（并登记令牌）
 * @param[in] id   发送 PDU 下标
 * @param[in] data 数据（长度已由调用方校验）
 * @param[in] len  长度
 * @return 驱动返回码：HAL_OK 已受理 / HAL_ERR_CAN_TX_FULL 邮箱忙 / 其它为终态错误
 * @note  只有 `HAL_OK` 才置 `in_flight`：失败受理**不产生**该令牌的确认，
 *        提前置位会留下一个永远等不到的"在途请求"，把后续确认全判成串号。
 */
static hal_status_t canif_send_now(canif_pdu_id_t id, const uint8_t *data, uint8_t len)
{
    const cfg_canif_tx_pdu_t *c = &cfg_canif.tx[id];
    hal_can_t     *bus = hal_can_get_ch(c->controller);
    hal_can_frame_t frame;
    hal_status_t   rc;
    uint32_t       token;

    if (bus == NULL) {
        return HAL_ERR_PARAM;
    }
    frame.id      = c->id;
    frame.id_type = c->id_type;
    frame.dlc     = len;
    (void)memcpy(frame.data, data, len);

    token = canif_next_token();
    rc = hal_can_send_tracked(bus, &frame, token);
    if (rc == HAL_OK) {
        s_tx[id].in_flight = 1U;
        s_tx[id].token     = token;
    }
    return rc;
}

/**
 * @brief 该 PDU 的控制器当前是否**可受理**新请求
 * @param[in] c 发送 PDU 配置（只读）
 * @return HAL_OK = 可受理；否则为应直接回给调用方的错误码
 * @retval HAL_ERR_PARAM       控制器实例不存在（配置与裁剪不一致）
 * @retval HAL_ERR_NOT_READY   未初始化 / 未启动
 * @retval HAL_ERR_CAN_BUS_OFF 控制器处于 bus-off
 *
 * @details 判据与 HAL 的 `can_send_impl()` **同源**：`started` 标志 + `ESR1.FLTCONF==2`。
 *          同源才有意义 —— "直投"与"入队"两条路对同一状态必须给出同一个错误码，
 *          否则调用方要先猜队列里有没有货，才知道拿到的 NOT_READY 算不算数。
 * @note    **为什么必须在分叉前判，而不是只靠 `hal_can_send_tracked()` 的返回值**：
 *          队列非空时本层根本不调 HAL（顺序即调用顺序，只能入队），控制器停了也照收；
 *          请求一直排到下一次 MainFunction 才被清成 CANCELLED，而调用方在**受理那一刻**
 *          拿到的是 HAL_OK —— 通信早就不可用，它却以为发出去了（评审 RC-02）。
 * @note    状态归 HAL 所有，本层只查询不写：`started` / `start_gen` 的唯一写者仍是 HAL。
 */
static hal_status_t canif_ctrl_ready(const cfg_canif_tx_pdu_t *c)
{
    hal_can_t *bus = hal_can_get_ch(c->controller);

    if (bus == NULL) {
        return HAL_ERR_PARAM;
    }
    if ((!hal_can_is_initialized(bus)) || (!hal_can_is_started(bus))) {
        return HAL_ERR_NOT_READY;
    }
    if (hal_can_get_error_state(bus) == HAL_CAN_ERRORSTATE_BUSOFF) {
        return HAL_ERR_CAN_BUS_OFF;
    }
    return HAL_OK;
}

/**
 * @brief 尝试把队首发出去（确认即补发 / MainFunction 兜底共用）
 * @note  驱动忙时留在队首，下一圈再试；**不重排、不丢弃**。
 */
static void canif_tx_flush(canif_pdu_id_t id)
{
    canif_buf_slot_t slot;
    hal_status_t rc;
    uint8_t dropped;

    if (!canif_tx_enabled(cfg_canif.tx[id].controller)) {
        return;
    }
    if (s_tx[id].in_flight != 0U) {
        return;
    }

    /* ★① 先清"跨越停机"的陈旧条目（评审 F6-02）。
     *   判据是**入队世代 ≠ 当前世代**，不看本次投递的返回值 ——
     *   stop 与 start 都发生在两次 MainFunction 之间时，HAL 早已恢复可受理，
     *   光看 `canif_send_now` 的返回值根本发现不了，旧命令会被当成正常帧发出。
     *   这一步必须在 peek 之前：清了之后队首才是本世代的条目。 */
    (void)canif_buf_cancel_stale(id, canif_ctrl_gen(cfg_canif.tx[id].controller));

    /* ★①b 清理步骤会调上层取消回调，而回调**允许重入** @ref CanIf_Transmit。
     *   重入可能已经直投一条新请求（in_flight=1）并把另一条入队；此时若继续投递
     *   队首，就会用新令牌**覆盖**那条在途请求的令牌 —— 它随后到达的确认被判成
     *   "迟到令牌"，终态永远不来（评审 RC-01：应投 1 条、实投 2 条；应留 1 条、实留 0 条）。
     *   ⇒ **不变量**：任何调用过上层回调的位置之后，都必须重新判一次在途状态。 */
    if (s_tx[id].in_flight != 0U) {
        return;
    }

    if (canif_buf_peek(id, &slot) == 0U) {
        return;
    }
    rc = canif_ctrl_ready(&cfg_canif.tx[id]);
    if (rc == HAL_OK) {
        rc = canif_send_now(id, slot.data, slot.len);
    }
    if (rc == HAL_OK) {
        canif_buf_drop_head(id);
        return;
    }
    /* ★② 控制器不可用（未启动 / bus-off / 参数错）：**逐条终结整队**。
     *   这一类失败没有在途请求，因此永远等不到驱动侧的 `CANCELLED` 确认；
     *   若把队列留着，控制器恢复后 MainFunction 会把**陈旧命令**重放出去
     *   （"停机时排队的解锁命令，重启后自己发了"）。丢弃要计数，不是静默。
     *   ⚠ 曾经这里直接 `lwrb_reset` 抹掉整队 —— 上层收不到任何终态（评审 F6-01），
     *     现在逐条出队并回调取消，`tx_cancelled` 与 `tx_dropped_offline` 同时增长。
     *   驱动忙（TX_FULL）不属于这一类 —— 那是暂时的，留在队首下一圈再试。 */
    if (rc != HAL_ERR_CAN_TX_FULL) {
        dropped = canif_buf_cancel_all(id);
        s_stats.tx_dropped_offline += (uint32_t)dropped;
    }
}

/** @brief 入队失败的可观测化：统一记 `tx_rejected` 并返回 TX_FULL */
static hal_status_t canif_enqueue(canif_pdu_id_t id, const uint8_t *data, uint8_t len)
{
    if (canif_buf_push(id, data, len) == 0U) {
        s_stats.tx_rejected++;
        return HAL_ERR_CAN_TX_FULL;
    }
    s_stats.tx_buffered++;
    return HAL_OK;
}

/* ================================================================
 * 对外接口
 * ================================================================ */

hal_status_t CanIf_Init(void)
{
    uint8_t i;
    hal_status_t rc;

    if (s_inited != 0U) {
        return HAL_OK;      /* 幂等：重复装配不算错 */
    }
    if ((cfg_canif.hrh == NULL) || (cfg_canif.rx == NULL) || (cfg_canif.tx == NULL)) {
        return HAL_ERR_PARAM;
    }

    /* ── 校验：一张"能编过但某条永远发不出去"的表，比一个明确错误码昂贵得多 ── */
    for (i = 0U; i < CFG_CANIF_TX_PDU_NUM; i++) {
        const cfg_canif_tx_pdu_t *c = &cfg_canif.tx[i];

        if ((c->controller >= CFG_CAN_COUNT) || (hal_can_get_ch(c->controller) == NULL)) {
            return HAL_ERR_PARAM;       /* 控制器不存在（配置或裁剪不一致） */
        }
        if (canif_id_ok(c->id, c->id_type) == 0U) {
            return HAL_ERR_PARAM;       /* ID 与 IDE 不符 */
        }
        if ((c->dlc > HAL_CAN_MAX_DLC) || (c->buf_depth > CFG_CANIF_TX_BUF_MAX)) {
            return HAL_ERR_PARAM;
        }
        if (!canif_link_usable(c->link, true)) {
            return HAL_ERR_PARAM;
        }
        /* 按本 PDU 的深度定制容量：`depth × 条目 + 1`（lwrb 保留 1 字节区分满/空）。
         * depth=0 时容量为 1 字节 ⇒ 任何整条入队都会被拒，等价"不缓冲"。 */
        if (lwrb_init(&s_tx[i].rb, s_tx_store[i],
                      (lwrb_sz_t)((uint32_t)c->buf_depth * CANIF_TX_SLOT_BYTES + 1U)) == 0U) {
            return HAL_ERR_PARAM;
        }
        canif_buf_clear((canif_pdu_id_t)i);
        s_tx[i].in_flight = 0U;
        s_tx[i].token     = 0U;
    }
    for (i = 0U; i < CFG_CANIF_HRH_NUM; i++) {
        const cfg_canif_hrh_t *h = &cfg_canif.hrh[i];

        uint8_t j;
        const hal_can_mb_cfg_t *mb = hal_can_get_ch_mb(h->controller);
        if ((h->controller >= CFG_CAN_COUNT) || (hal_can_get_ch(h->controller) == NULL) ||
            (mb == NULL) || (h->mb >= mb->rx_filter_num)) {
            return HAL_ERR_PARAM;
        }
        for (j = 0U; j < i; j++) {
            if ((cfg_canif.hrh[j].controller == h->controller) && (cfg_canif.hrh[j].mb == h->mb)) {
                return HAL_ERR_PARAM;
            }
        }
        if ((h->sw_filter == 0U) && (h->rx_num != 1U)) {
            return HAL_ERR_PARAM;
        }
        if ((h->sw_filter > 1U) || (h->rx_num == 0U)) {
            return HAL_ERR_PARAM;
        }
        if (((uint16_t)h->rx_first + (uint16_t)h->rx_num) > (uint16_t)CFG_CANIF_RX_PDU_NUM) {
            return HAL_ERR_PARAM;       /* 区间越界：RxPduId 会指到表外 */
        }
    }
    for (i = 0U; i < CFG_CANIF_RX_PDU_NUM; i++) {
        const cfg_canif_rx_pdu_t *r = &cfg_canif.rx[i];

        if (canif_id_ok(r->id, r->id_type) == 0U) {
            return HAL_ERR_PARAM;
        }
        if ((r->mask == 0U) || (r->mask > canif_id_mask_limit(r->id_type))) {
            /* 掩码为 0 ⇒ `(id & 0) == (r->id & 0)` 恒为真 ⇒ 该表项匹配一切，
             * **后面的表项永远轮不到**。这不是"配得更宽松"，是静默遮蔽。
             *
             * 想表达"这个邮箱全收"，正确做法是 `hrh->sw_filter = 0`（跳过本层过滤、
             * 直接落到 `rx_first` 那条）—— 不要用 PDU 掩码写 0 来表达。
             *
             * ⚠ 两张表都有叫 `mask` 的字段，含义相反，混了不会编译报错：
             *   - `cfg_can` 的 `hal_can_mb_filter_t::mask`（硬件验收掩码）**0 = 全收**；
             *   - `cfg_canif` 的 `cfg_canif_rx_pdu_t::mask`（软件过滤掩码）**0 = 匹配一切**。 */
            return HAL_ERR_PARAM;
        }
        if ((r->dlc > HAL_CAN_MAX_DLC) || (!canif_link_usable(r->link, true))) {
            return HAL_ERR_PARAM;
        }
    }

    /* ── 注册 HAL 入口：确认回调只允许一个所有者，失败要如实上报 ── */
    rc = hal_can_set_tx_confirm(CanIf_TxConfirmation);
    if (rc != HAL_OK) {
        return rc;      /* HAL_ERR_BUSY：别人已注册，静默替换会导致双确认 */
    }

    /* ── 接收回调按控制器注册；同一控制器重复注册由 HAL 去重 ── */
    for (i = 0U; i < CFG_CANIF_HRH_NUM; i++) {
        hal_can_t *bus = hal_can_get_ch(cfg_canif.hrh[i].controller);

        if (bus != NULL) {
            hal_can_set_rx_callback(bus, CanIf_RxIndication);
        }
    }

    (void)memset(&s_stats, 0, sizeof(s_stats));
    s_token_seq = 0U;
    for (i = 0U; i < CFG_CAN_COUNT; i++) {
        s_mode[i] = CANIF_ONLINE;
    }
    s_inited    = 1U;
    return HAL_OK;
}

static hal_status_t canif_channel_status(uint8_t ch)
{
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((ch >= CFG_CAN_COUNT) || (hal_can_get_ch(ch) == NULL)) {
        return HAL_ERR_PARAM;
    }
    return HAL_OK;
}

/* 切换期间禁止同路重入提交，避免取消通知把新请求塞回待清队列。 */
static void canif_cancel_channel(uint8_t ch)
{
    uint8_t i;

    for (i = 0U; i < CFG_CANIF_TX_PDU_NUM; i++) {
        if (cfg_canif.tx[i].controller == ch) {
            s_stats.tx_dropped_offline += (uint32_t)canif_buf_cancel_all(i);
        }
    }
}

hal_status_t CanIf_SetPduMode(uint8_t controller, canif_pdu_mode_t mode)
{
    hal_status_t rc = canif_channel_status(controller);

    if (rc != HAL_OK) {
        return rc;
    }
    if ((uint32_t)mode > (uint32_t)CANIF_ONLINE) {
        return HAL_ERR_PARAM;
    }
    if (s_switching[controller]) {
        return HAL_ERR_BUSY;
    }
    s_switching[controller] = true;
    s_mode[controller] = mode;
    if ((mode == CANIF_OFFLINE) || (mode == CANIF_RX_ONLY)) {
        canif_cancel_channel(controller);
    }
    s_switching[controller] = false;
    return HAL_OK;
}

hal_status_t CanIf_GetPduMode(uint8_t controller, canif_pdu_mode_t *mode)
{
    hal_status_t rc = canif_channel_status(controller);

    if (mode == NULL) {
        return HAL_ERR_PARAM;
    }
    if (rc == HAL_OK) {
        *mode = s_mode[controller];
    }
    return rc;
}

hal_status_t CanIf_SetControllerMode(uint8_t controller, canif_controller_mode_t mode)
{
    hal_status_t rc = canif_channel_status(controller);

    if (rc != HAL_OK) {
        return rc;
    }
    if ((mode != CANIF_STARTED) && (mode != CANIF_STOPPED)) {
        return HAL_ERR_PARAM;
    }
    if (s_switching[controller]) {
        return HAL_ERR_BUSY;
    }
    s_switching[controller] = true;
    if (mode == CANIF_STOPPED) {
        rc = hal_can_stop_ch(controller);
        canif_cancel_channel(controller);
    } else if (!hal_can_is_started(hal_can_get_ch(controller))) {
        rc = hal_can_start_ch(controller);
    } else {
        rc = HAL_OK;
    }
    s_switching[controller] = false;
    return rc;
}

hal_status_t CanIf_GetControllerMode(uint8_t controller, canif_controller_mode_t *mode)
{
    hal_status_t rc = canif_channel_status(controller);

    if (mode == NULL) {
        return HAL_ERR_PARAM;
    }
    if (rc == HAL_OK) {
        *mode = hal_can_is_started(hal_can_get_ch(controller)) ? CANIF_STARTED : CANIF_STOPPED;
    }
    return rc;
}

hal_status_t CanIf_Transmit(canif_pdu_id_t tx_pdu_id, const uint8_t *data, uint8_t len)
{
    const cfg_canif_tx_pdu_t *c;
    hal_status_t rc;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((tx_pdu_id >= (canif_pdu_id_t)CFG_CANIF_TX_PDU_NUM) || (data == NULL)) {
        return HAL_ERR_PARAM;
    }
    c = &cfg_canif.tx[tx_pdu_id];
    if (len != c->dlc) {
        return HAL_ERR_PARAM;       /* 长度必须恰好等于表里登记的 DLC */
    }

    /* ★ 准入判定必须在**分叉之前**（评审 RC-02）：队列非空时本层不会调 HAL，
     *   少了这一步，"停机/掉总线仍受理"只在排队那一支成立，而调用方拿到的是 HAL_OK。
     *   拒绝即在此结束：不入队、不计入受理数、不产生终态回调（与直投分支同一语义）。 */
    if (!canif_tx_enabled(c->controller)) {
        return HAL_ERR_NOT_READY;
    }
    rc = canif_ctrl_ready(c);
    if (rc != HAL_OK) {
        return rc;
    }

    /* 有在途或有排队 → 只能入队（顺序即调用顺序） */
    if ((s_tx[tx_pdu_id].in_flight != 0U) || (canif_buf_count(tx_pdu_id) != 0U)) {
        rc = canif_enqueue(tx_pdu_id, data, len);
        if (rc == HAL_OK) {
            s_stats.tx_accepted++;
        }
        return rc;
    }

    rc = canif_send_now(tx_pdu_id, data, len);
    if (rc == HAL_OK) {
        s_stats.tx_direct++;
        s_stats.tx_accepted++;
        return HAL_OK;
    }
    if (rc != HAL_ERR_CAN_TX_FULL) {
        /* NOT_READY / BUS_OFF / PARAM：**不排队** —— 恢复后重放陈旧控制命令比丢一帧更危险。
         * 周期报文由 Com 的下一周期重发覆盖。 */
        return rc;
    }

    rc = canif_enqueue(tx_pdu_id, data, len);
    if (rc == HAL_OK) {
        s_stats.tx_accepted++;
    }
    return rc;
}

void CanIf_TxConfirmation(uint8_t controller, uint32_t can_id, uint32_t req_token,
                          hal_status_t result)
{
    canif_pdu_id_t id;

    if (req_token == HAL_CAN_TOKEN_NONE) {
        s_stats.tx_untracked++;     /* 来自 hal_can_send（shell `can send`）：不归本层管 */
        return;
    }

    for (id = 0U; id < (canif_pdu_id_t)CFG_CANIF_TX_PDU_NUM; id++) {
        if ((s_tx[id].in_flight != 0U) && (s_tx[id].token == req_token)) {
            break;
        }
    }
    if (id >= (canif_pdu_id_t)CFG_CANIF_TX_PDU_NUM) {
        /* 迟到（超时/取消之后才回来）或串号：**不动任何 PDU 状态**。
         * 这是"令牌"相对"按 CAN ID 匹配"的核心价值 —— 旧确认永远不会算到新请求头上。 */
        s_stats.tx_stale_token++;
        return;
    }

    s_tx[id].in_flight = 0U;
    s_tx[id].token     = 0U;

    /* 一致性核对：令牌对上了，但 ID/控制器与表不符 ⇒ 配置漂移或串号，必须计数。
     * ★ 这类确认**不得按 HAL_OK 上报**：元数据对不上，说明这条确认无法归属到本 PDU
     *   的请求；若当成功，CanTp 会把这一帧记成已确认（若它是最后一帧，还会让 UDS
     *   提交会话/安全状态）。统一降级成硬件错误，让上层走失败终态并允许重发。 */
    if ((can_id != cfg_canif.tx[id].id) || (controller != cfg_canif.tx[id].controller)) {
        s_stats.tx_id_mismatch++;
        if (result == HAL_OK) {
            result = HAL_ERR_HARDWARE;
        }
    }

    switch (result) {
    case HAL_OK:
        s_stats.tx_confirmed++;
        break;
    case HAL_ERR_CAN_CANCELLED:
        /* 停机/反初始化取消：**逐条终结队列** —— 结果未知，重放陈旧命令比丢更危险。
         * 本条（在途那条）单独计一次；排队的每一条由 cancel_all 各自计数并回调，
         * 否则上层只等到 1 个终态却有 N 个已受理请求（评审 F6-01）。 */
        s_stats.tx_cancelled++;
        (void)canif_buf_cancel_all(id);
        break;
    default:
        /* ★ 只记**首次**失败。CAN 通路故障（无 ACK、bus-off 前的连续失败）会持续，
         *   逐条上报会让 Det 的 32 条环在一次拥塞里被同一错误刷满，把更早的
         *   初始化错误挤掉。后续失败次数仍由 `canif` 命令的 tx_failed 体现。
         *   instance_id 填 0：CanIf 是模块级事件，"哪条 PDU 失败"看命令面统计。 */
        if (s_stats.tx_failed == 0U) {
            Det_ReportError((uint16_t)DET_MOD_CANIF, 0U, 0U,
                            (uint16_t)((result < 0) ? -(int32_t)result : (int32_t)result));
        }
        s_stats.tx_failed++;
        break;
    }

    canif_tx_indicate(id, result);

    if (result != HAL_ERR_CAN_CANCELLED) {
        canif_tx_flush(id);     /* 确认即补发：把等待缩短到一个确认周期 */
    }
}

void CanIf_RxIndication(const hal_can_rx_event_t *event)
{
    const cfg_canif_hrh_t    *hrh = NULL;
    const cfg_canif_rx_pdu_t *pdu;
    canif_rx_link_cb_t        cb;
    uint8_t i;
    uint8_t j = 0U;
    canif_pdu_id_t id;

    if ((event == NULL) || (s_inited == 0U)) {
        return;
    }

    if ((event->controller < CFG_CAN_COUNT) &&
        ((s_mode[event->controller] == CANIF_OFFLINE) || (s_mode[event->controller] == CANIF_TX_ONLY))) {
        s_stats.rx_offline++;
        return;
    }
    if (canif_id_ok(event->frame.id, event->frame.id_type) == 0U) {
        s_stats.rx_unmatched++;
        return;
    }
    /* ① 找 HRH：(控制器, 邮箱) 二元组 —— 只比邮箱号会把两路报文混成一路 */
    for (i = 0U; i < CFG_CANIF_HRH_NUM; i++) {
        if ((cfg_canif.hrh[i].controller == event->controller) &&
            (cfg_canif.hrh[i].mb == event->mb)) {
            hrh = &cfg_canif.hrh[i];
            break;
        }
    }
    if (hrh == NULL) {
        s_stats.rx_no_hrh++;    /* 邮箱没登记：改了 cfg_can.c 滤波表却没同步本表 */
        return;
    }

    /* ② 软过滤：IDE + (ID & mask)。硬件滤过一遍不代表这里可以省 —— 掩码分组靠它 */
    if (hrh->sw_filter != 0U) {
        for (j = 0U; j < hrh->rx_num; j++) {
            const cfg_canif_rx_pdu_t *r = &cfg_canif.rx[hrh->rx_first + j];

            if ((event->frame.id_type == r->id_type) &&
                ((event->frame.id & r->mask) == (r->id & r->mask))) {
                break;
            }
        }
        if (j >= hrh->rx_num) {
            s_stats.rx_unmatched++;
            return;
        }
    }

    id  = (canif_pdu_id_t)(hrh->rx_first + j);
    pdu = &cfg_canif.rx[id];

    /* ③ 长度校验：先按 ID 命中再查长度，才能把"没配"与"长度不对"分开计数 */
    if (event->frame.dlc != pdu->dlc) {
        s_stats.rx_bad_dlc++;
        return;
    }

    /* ④ 路由 */
    cb = s_rx_link[pdu->link];
    if (cb == NULL) {
        s_stats.rx_no_link++;   /* 命中了但链路没注册：配置对了、装配没接 */
        return;
    }
    s_stats.rx_accepted++;
    cb(id, event->frame.data, event->frame.dlc, event->rx_at_ms);
}

void CanIf_MainFunction(void)
{
    uint8_t i;

    if (s_inited == 0U) {
        return;
    }
    for (i = 0U; i < CFG_CANIF_TX_PDU_NUM; i++) {
        canif_tx_flush((canif_pdu_id_t)i);
    }
}

hal_status_t CanIf_RegisterRxLink(canif_link_t link, canif_rx_link_cb_t cb)
{
    if ((!canif_link_usable(link, false)) || (cb == NULL)) {
        return HAL_ERR_PARAM;
    }
    if (s_rx_link[link] == cb) {
        return HAL_OK;      /* 幂等 */
    }
    if (s_rx_link[link] != NULL) {
        return HAL_ERR_BUSY;    /* 拒绝静默替换：旧消费者的请求会永远等不到 */
    }
    s_rx_link[link] = cb;
    return HAL_OK;
}

hal_status_t CanIf_RegisterTxConfirm(canif_link_t link, canif_tx_confirm_cb_t cb)
{
    if ((!canif_link_usable(link, false)) || (cb == NULL)) {
        return HAL_ERR_PARAM;
    }
    if (s_tx_link[link] == cb) {
        return HAL_OK;
    }
    if (s_tx_link[link] != NULL) {
        return HAL_ERR_BUSY;
    }
    s_tx_link[link] = cb;
    return HAL_OK;
}

void CanIf_GetStats(canif_stats_t *out)
{
    if (out != NULL) {
        *out = s_stats;     /* 本层无 ISR 写入 ⇒ 逐字段复制即一致快照 */
    }
}

uint8_t CanIf_GetTxCount(void)
{
    return (uint8_t)CFG_CANIF_TX_PDU_NUM;
}

hal_status_t CanIf_GetTxInfo(canif_pdu_id_t tx_pdu_id, canif_tx_info_t *out)
{
    const cfg_canif_tx_pdu_t *c;

    if ((tx_pdu_id >= (canif_pdu_id_t)CFG_CANIF_TX_PDU_NUM) || (out == NULL)) {
        return HAL_ERR_PARAM;
    }
    c = &cfg_canif.tx[tx_pdu_id];
    out->id         = c->id;
    out->id_type    = (uint8_t)c->id_type;
    out->controller = c->controller;
    out->dlc        = c->dlc;
    out->buf_depth  = c->buf_depth;
    out->link       = c->link;
    return HAL_OK;
}

hal_status_t CanIf_GetTxState(canif_pdu_id_t tx_pdu_id, canif_tx_state_t *state,
                              uint8_t *queued)
{
    if (tx_pdu_id >= (canif_pdu_id_t)CFG_CANIF_TX_PDU_NUM) {
        return HAL_ERR_PARAM;
    }
    if (state != NULL) {
        if (s_tx[tx_pdu_id].in_flight != 0U) {
            *state = CANIF_TX_IN_FLIGHT;
        } else if (canif_buf_count(tx_pdu_id) != 0U) {
            *state = CANIF_TX_QUEUED;
        } else {
            *state = CANIF_TX_IDLE;
        }
    }
    if (queued != NULL) {
        *queued = canif_buf_count(tx_pdu_id);
    }
    return HAL_OK;
}
