/**
 * @file    com.h
 * @brief   Com runtime（首版）：周期/事件发送、接收超时监督、I-PDU 组开关
 *
 * @details 本版**只做 PDU 粒度**：不解包信号、不做信号质量（T12 Binding 负责）。
 *          每件"做"配一条"不做"：
 *
 * | 做 | 不做 |
 * |---|---|
 * | 按绝对时刻调度周期发送（不累加漂移） | 不做信号打包（T12 用 codec 适配层填 payload） |
 * | 事件发送带最小间隔 | 不做信号/信号组过滤（T12/T13） |
 * | 接收超时：**首次**与**后续**分开监督、恢复计数 | 不做 E2E/校验和/计数器（整车约定单独适配） |
 * | I-PDU 组（收/发各一组位图） | 不做 ComM/网络管理（T31/T33） |
 *
 * @section COM_TIME 时基与调度：裸机 / FreeRTOS 为什么同一套代码都对
 * - **Com 自身的"现在"只有一处来源**：@ref Com_Port_NowMs（`com_port.c` 里转调
 *   `hal_systick_ms()`）。Com 不直接调用 HAL 计时函数，也不认识 tick 频率；
 * - ⚠ **换时基时必须一起换的两处**：接收时间戳 `rx_at_ms` 是 HAL 在
 *   `hal_can*_cvm014x.c` 的 ISR 里用 `hal_systick_ms()` 打的，经 CanIf →
 *   LSduR → PduR 原样传进来。若只把 `com_port.c` 换成 RTOS tick 而接收时间戳
 *   仍来自 HAL 毫秒，两者起点/回绕行为不同，`now - last_ms` 可能下溢成极大值
 *   ⇒ **刚收到帧就判超时**。因此"只改 com_port.c"只对发送方向成立；
 *   换时基的正确做法是让两处同源（继续共用 HAL 毫秒，或把 ISR 时间戳一起换）；
 * - **调度用绝对时刻**：`next = next + cycle`，不是 `delay(cycle)`。
 *   调用周期抖动只会让"发得稍晚"，不会让周期累计漂移；
 * - **落后就跳过，不补发**：若 `now - next > cycle`（任务被长时间占用、或
 *   RTOS 调度让出），本轮只发一帧并把基准挪到 `now + cycle`，同时计
 *   `tx_late`。**不允许**连续补发——那会在总线恢复/任务饿死后制造突发；
 * - **对调用节奏没有假设**：1 ms 调一次最好；10 ms 也正确（只是粒度变粗）。
 *   FreeRTOS 下把它放进一个任务循环即可，裸机下放进 `board_task_poll`。
 *
 * @section COM_RX_TIMEOUT 超时语义（按 AUTOSAR 默认）
 * 每个 RX PDU 两个门限：
 *   - `timeout_first_ms`：**一帧都没收到过**时的门限（上电/复位后）；
 *   - `timeout_after_ms`：收到过之后、两帧之间允许的最大间隔。
 * 超时后状态置 `TIMEOUT` 并计数；再收到帧恢复 `OK` 并计 `rx_recovered`。
 * **超时不等于数据清零**：载荷保留最后值，质量标记由读者判断（T12 映射到信号）。
 *
 * ⚠ **监督是采样式，粒度 = 调用周期**（与 AUTOSAR deadline monitoring 一致）：
 * 判定发生在 @ref Com_MainFunction 里，用"此刻"与 `last_ms` 比较。
 * 若两帧间隔超门限，但两帧在**同一个调用周期内**先后到达，`last_ms` 已被新帧
 * 覆盖 ⇒ 这一次超时（和随之的恢复）**不会被记录**。
 * 所以：1 ms 调用与 10 ms 调用对同一条总线的超时计数**不保证相等**，
 * 10 ms 只能看到 ≥10 ms 的间隔。选门限时应让 `timeout_*_ms` 远大于调用周期
 * （例如门限 100 ms、周期 10 ms），不要把门限压到周期量级来"抓偶发"。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：① `Com_GetRx` 补输出缓冲长度参数（原实现按内部 len 无条件拷贝，调用方给小块即越界）；② `tx_failed` 拆成 `tx_submit_failed`（PduR/CanIf 当场拒绝）与 `tx_bus_failed`（确认回来是失败）并新增 `tx_confirmed` —— 两者混在一个计数器里，台架无法区分"没提交"和"提交了但没上总线"；③ 新增 `rx_bad_len`（长度不符原先静默 return，无从判断是没收到还是长度错） |
 * | V1.2.0 | 2026-10-29 | binbina | 新增 `com_rx_snapshot_t` + `Com_GetRxSnapshot`（T12 评审 P0-3）：首次超时后 `state` 同样是 TIMEOUT，单看状态无法区分"从未收到"与"有旧值但超时"；接收历史 + 序号由 Com（唯一所有者）给出，`Com_GetRx` 保持原合同不变 |
 *
 * @ingroup bsw_com
 */
#ifndef COM_H
#define COM_H

#include <stdbool.h>
#include <stdint.h>

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief RX PDU 的状态（对读者可见的"质量"的最小形式） */
typedef enum {
    COM_RX_WAITING_FIRST = 0,   /**< 还没收到过第一帧 */
    COM_RX_OK            = 1,   /**< 在超时门限内收到过 */
    COM_RX_TIMEOUT       = 2    /**< 首次/后续超时（载荷保留最后值） */
} com_rx_state_t;

/** @brief Com 统计（每个计数都要有消费者：`com stat`） */
typedef struct {
    uint32_t tx_sent;          /**< **交给 PduR 受理**的帧数（不代表已上总线，见 tx_confirmed） */
    uint32_t tx_submit_failed; /**< 提交时被拒的帧数（PduR 表缺项/组关，或 CanIf 当场返错） */
    uint32_t tx_bus_failed;    /**< 已受理但**确认失败**的帧数（20 ms 超时/取消/Bus-Off） */
    uint32_t tx_confirmed;     /**< 收到**成功**发送确认的帧数（= 真正上总线且有 ACK） */
    uint32_t tx_late;          /**< 落后超过一个周期、被跳过的次数 */
    uint32_t tx_group_off;     /**< 因 I-PDU 组关闭未发送的周期次数 */
    uint32_t tx_event_dropped; /**< 事件请求在最小间隔内被合并/丢弃的次数 */
    uint32_t tx_no_data;       /**< 到期但没有载荷而跳过的次数（T12 未接时的正常现象） */
    uint32_t tx_request_on_periodic; /**< 对周期 PDU 调 @ref Com_RequestTx 被拒的次数
                                          （周期 PDU 按节拍发，不支持提前触发） */
    uint32_t rx_count;         /**< 收到的帧数 */
    uint32_t rx_group_off;     /**< 因组关闭被忽略的帧数 */
    uint32_t rx_bad_len;       /**< I-PDU 命中但长度与配置 DLC 不符的帧数（载荷不更新） */
    uint32_t rx_unknown;       /**< 不在 RX 表里的上层 I-PDU（配置漂移） */
    uint32_t rx_timeout_first; /**< 首次超时次数（每 PDU 只计一次，直到恢复） */
    uint32_t rx_timeout_after; /**< 后续超时次数 */
    uint32_t rx_recovered;     /**< 超时后恢复的次数 */
} com_stats_t;

/**
 * @brief 初始化：缓存表、清状态、把 TX 基准设为"立即到期"
 * @return HAL_OK；表为空或配置非法（组号越界/DLC>8/同一 PDU 重复）时 HAL_ERR_PARAM
 * @note  **不是严格幂等**：重复调用会复位通信状态——丢弃待发载荷与 pending、
 *        周期基准重置为"立即到期"、首次超时重新起算、所有 I-PDU 组重新打开；
 *        但**保留累计统计与已收到的 RX 载荷**。
 *        装配期只调一次；若将来需要"受控重启通信"，应另设接口并在合同里
 *        写明在途请求与统计如何处理，不要靠重复 Init 实现。
 * @pre   必须在 @ref PduR_Init 之后调用（发送路径要用 PduR_Transmit）。
 * @note  同一 `pdu` 在 TX 表或 RX 表内重复出现时直接拒绝：查表/查状态都按 pdu
 *        命中第一条，重复项会导致"同一帧发两次"或"第二条永不更新"。
 */
hal_status_t Com_Init(void);

/**
 * @brief 周期推进：发周期帧、处理事件帧、检查接收超时
 * @note  非阻塞、有界；调用节奏由拥有者决定（裸机主循环 / RTOS 任务）。
 *        同一上下文唯一所有者，禁止多任务并发调用。
 */
void Com_MainFunction(void);

/**
 * @brief 上层写入待发载荷（T12 的 codec 适配层调用；本版由测试/台架用）
 * @param[in] tx_idx TX 表下标
 * @param[in] data   载荷（本函数**复制**进内部缓冲）
 * @param[in] len    长度；必须等于该 PDU 的 DLC
 * @return HAL_OK / HAL_ERR_PARAM / HAL_ERR_NOT_INIT
 * @note  周期 PDU 每周期发送缓冲里的最新内容；事件 PDU 还需要 @ref Com_RequestTx。
 */
hal_status_t Com_UpdateTx(uint8_t tx_idx, const uint8_t *data, uint8_t len);

/**
 * @brief 请求发送一个**事件 PDU**（`cycle_ms == 0`）
 * @note  周期 PDU **不支持**提前触发：返回 @ref HAL_ERR_PARAM 并计
 *        @ref com_stats_t::tx_request_on_periodic。需要"状态变化立即上报"时，
 *        把该 PDU 配成事件型（`cycle_ms = 0` + `min_interval_ms` 限流），
 *        不要把周期帧当事件帧用。
 * @note  最小间隔只约束"两次发送之间"：**从未成功发过时不检查**（否则上电后
 *        第一次请求会被虚构的"上次时刻 0"丢掉）。
 * @param[in] tx_idx TX 表下标
 * @return HAL_OK；组关闭/最小间隔未到/下标非法时返回 HAL_ERR_PARAM
 * @note  最小间隔内的请求会**合并**（不排队），计入 `tx_event_dropped`。
 */
hal_status_t Com_RequestTx(uint8_t tx_idx);

/**
 * @brief 接收指示（由 PduR 调用）
 * @param[in] upper_pdu 上层 I-PDU 号
 * @param[in] data      载荷（本函数复制）
 * @param[in] len       长度
 * @param[in] rx_at_ms  HAL 的 ISR 观测时刻（**用这个判超时**，不用回调执行时刻）
 */
void Com_RxIndication(uint16_t upper_pdu, const uint8_t *data, uint8_t len,
                      uint32_t rx_at_ms);

/**
 * @brief 发送确认（由 PduR 调用）：首版只计数，失败不自动重试
 * @param[in] upper_pdu 上层 I-PDU 号
 * @param[in] result    PduR/CanIf 的结果
 */
void Com_TxConfirmation(uint16_t upper_pdu, hal_status_t result);

/**
 * @brief 读 RX PDU 的状态与最后载荷
 * @param[in]  rx_idx  RX 表下标
 * @param[out] state   状态（可为 NULL）
 * @param[out] data    载荷拷贝（可为 NULL；非 NULL 时按表里的 DLC 拷贝 @p max 个可用字节）
 * @param[in]  max     @p data 的容量（字节）。**必须 >= 该 PDU 的 DLC**，
 *                     否则返回 @ref HAL_ERR_PARAM 且**不写任何字节**
 * @param[out] last_ms 最后收到时刻（可为 NULL；从未收到时为 0）
 * @return HAL_OK / HAL_ERR_PARAM（下标越界或缓冲不足）/ HAL_ERR_NOT_INIT
 * @note   缓冲不足时**宁可报错也不做半拷贝**：截断拷贝会让调用方拿到"看起来成功
 *         但字段缺半"的数据，比明确失败更难查。
 * @warning 本函数按内部表项长度拷贝，最长 @ref HAL_CAN_MAX_DLC 字节；
 *          调用方不得传小于该值的缓冲区（否则 PARAM，不会越界）。
 * @note   本接口**不返回接收历史**：首次超时后 `state` 也是 TIMEOUT，
 *         单看状态无法区分"从未收到"与"有旧值但超时"。
 *         需要这个区分时用 @ref Com_GetRxSnapshot。
 */
hal_status_t Com_GetRx(uint8_t rx_idx, com_rx_state_t *state, uint8_t *data,
                       uint8_t max, uint32_t *last_ms);

/** @brief 一次读取的接收快照（载荷 + 状态 + 接收历史，单次调用内一致） */
typedef struct {
    com_rx_state_t state;          /**< WAITING_FIRST / OK / TIMEOUT */
    bool           ever_received;  /**< 是否**曾经**收到过有效帧（首次超时后仍为 false） */
    uint32_t       last_ms;        /**< 最后收到时刻的 ISR 观测值（从未收到为 0） */
    uint32_t       seq;            /**< 有效接收计数（每收到一帧 +1，可识别"同一版"） */
    uint8_t        len;            /**< 载荷长度（= 配置 DLC） */
    uint8_t        data[8];        /**< 最后载荷（未收到过时为 0；8 = CAN 经典帧上限，
                                       不引 hal_can.h：Com 不绑具体总线实现） */
} com_rx_snapshot_t;

/**
 * @brief 读一次接收快照：载荷/状态/接收历史在同一次调用内取出
 *
 * @details 为什么需要它（T12 评审 P0-3）：Signal Binding 要把 Com 状态映射成
 *          `NEVER / FRESH / STALE`。若只给 `state`：
 *          - 首次超时后 `state` 也是 TIMEOUT，但没有旧值可返回，应是 NEVER；
 *          - `last_ms == 0` 不能当"从未收到"的判据——零时刻也可能真收到帧。
 *          所以接收历史必须由 Com（唯一所有者）给出，不能让读者猜。
 *
 * @param[in]  rx_idx RX 表下标
 * @param[out] out    快照（非 NULL）
 * @return HAL_OK / HAL_ERR_PARAM（下标越界或 out 为 NULL）/ HAL_ERR_NOT_INIT
 * @note   非阻塞、无副作用；可在任意上下文调用（与 Com_MainFunction 同一所有者）。
 */
hal_status_t Com_GetRxSnapshot(uint8_t rx_idx, com_rx_snapshot_t *out);

/**
 * @brief 开/关 I-PDU 组（收、发共享同一组号空间，语义由调用方约定）
 * @param[in] group 组号（0..CFG_COM_GROUP_NUM-1）
 * @param[in] tx_on 发送组开关
 * @param[in] rx_on 接收组开关
 * @return HAL_OK / HAL_ERR_PARAM
 */
hal_status_t Com_SetPduGroup(uint8_t group, bool tx_on, bool rx_on);

/**
 * @brief 统计快照
 * @param[out] out 输出（NULL 时不做任何事）
 */
void Com_GetStats(com_stats_t *out);

/**
 * @brief 取**确认失败次数最多**的 TX PDU（诊断用）
 *
 * @details `com_stats_t::tx_bus_failed` 是全局计数，只能说明"有失败"，分不出是哪一帧。
 *          周期帧会一直重发、全局计数一直涨，现场只会看到"总线一直在失败"而定位不到 PDU。
 *          本接口给出"当前最差的那一帧"，配合 `com stat` 就能直指目标。
 *
 * @param[out] idx        TX 表下标 [0, CFG_COM_TX_NUM)；**全 0 失败时为 0xFF**
 * @param[out] fail_count 该表项的饱和失败次数
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_PARAM 输出指针为 NULL
 * @note  计数按 uint16 饱和，长时间跑不会溢出回绕成"看起来没失败"。
 */
hal_status_t Com_GetWorstTx(uint8_t *idx, uint16_t *fail_count);

#ifdef __cplusplus
}
#endif

#endif /* COM_H */
