/**
 * @file    cansm.h
 * @brief   CAN 总线状态管理：通信模式请求、Bus-Off 退避与恢复决策。
 * @details CanSM 是**总线可用性的唯一决策者**。它做三件事：
 *          ① 把 ComM 的通信模式请求翻译成对 HAL 的 start/stop（同步执行）；
 *          ② 轮询控制器错误态，对 Bus-Off 做退避计时与软件重启兜底；
 *          ③ 把"实际可用性"作为异步事实回报 ComM，而不是当成请求被受理。
 *
 *          **与下层 HAL 的分工**（见 `hal_can0_cvm014x.c` 的错误 ISR 注释）：
 *          HAL 只上报事实（`get_error_state()`、计数、粘滞错误码），**不持有恢复策略**；
 *          退避与重启由本模块独占，保证"Bus-Off 恢复只有一个决策者"。
 *
 *          **硬件自动恢复与软件重启的协调**：CVM0146 的 BOFFREC=0，控制器在
 *          Bus-Off 后通常会**自行**回到 error-active。因此本模块：
 *          - 检测到 BUSOFF 先只**观测并上报 NO**，启动退避，不立即重启；
 *          - 退避到期后**重新读取错误态**：已自行恢复 ⇒ 只更新事实，不动硬件；
 *            仍为 BUSOFF ⇒ 才执行 stop+start 兜底，且每次重启前退避加倍；
 *          - 连续重启达上限后不再重试，上报 `MODE_FAILED`，等上层显式干预。
 *
 *          **SILENT 依赖控制器的 listen-only 能力**：HAL 自 T18 起提供
 *          `hal_can_set_listen_only_ch()`（写 `CTRL1[LOM]`，内部做冻结往返）。
 *          本模块对 SILENT 的处理顺序是**先确保控制器在运行态、再设 LOM**——
 *          因为写 LOM 要求控制器不处于低功耗停止态（MDIS=1 时 CTRL1 不可写）。
 *          切回 FULL 时必须显式清 LOM，否则控制器会一直"只收不发"。
 *          板端若不提供该端口，初始化即失败——**不允许悄悄降级成"假装支持"**。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|T18 首版：模式请求 + Bus-Off 退避/兜底重启 + 实际可用性上报|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_MODE_CANSM_H
#define BCM_MODE_CANSM_H

#include <stdint.h>
#include <stdbool.h>

#include "mode_types.h"

/** @brief 单个网络的静态配置。 */
typedef struct {
    uint8_t  controller;      /**< hal_can 控制器号；与网络号解耦，允许 A 网用 CAN1。 */
    uint32_t backoff_ms;      /**< 首次退避时长（毫秒）。 */
    uint32_t backoff_max_ms;  /**< 退避上限，指数增长到此封顶。 */
    uint8_t  max_restarts;    /**< 连续软重启上限；达到后不再重试。 */
} CanSm_Config;

/**
 * @brief 板级与 HAL 接缝。
 * @note  用端口注入而不是直接调 `hal_can_*`：主机测试可以只桩这几个函数，
 *        不必链接整个 HAL。返回类型与 HAL 保持一致，板端实现是纯转发。
 */
typedef struct {
    /** @brief 让控制器进入正常模式（可收可发）。 */
    int  (*start)(uint8_t controller);
    /** @brief 让控制器停止（不再参与总线）。 */
    int  (*stop)(uint8_t controller);
    /**
     * @brief 设置 listen-only 模式（只收不发）。
     * @param[in] controller 控制器号。
     * @param[in] enable 真为只收不发；假为恢复正常收发。
     * @return 0 表示已写入并回读一致；非 0 表示失败，此时**不得**宣称模式已切换。
     * @note  调用方必须先保证控制器在运行态（低功耗停止态下 CTRL1 不可写）。
     */
    int  (*listen_only)(uint8_t controller, bool enable);
    /**
     * @brief 读取控制器当前错误态。
     * @param[in]  controller 控制器号。
     * @param[out] state 0=ACTIVE、1=PASSIVE、2=BUSOFF，与 `hal_can_error_state_t` 数值一致。
     * @return 0 表示读取成功；非 0 表示读不到（此时调用方**不得**假定总线健康）。
     */
    int  (*error_state)(uint8_t controller, uint8_t *state);
    /** @brief 回报某个事务的最终结果；对应 `ComM_Confirm`。 */
    Mode_Result (*confirm)(uint8_t net, uint32_t id, Mode_Level actual, Mode_Result result);
    /** @brief 上报与请求无关的实际模式变化；对应 `ComM_Observe`。 */
    Mode_Result (*observe)(uint8_t net, Mode_Level actual);
} CanSm_Ports;

/**
 * @brief 单个网络的可观测状态。
 * @note  `actual` 与 `target` 必须分开看：`target` 只是"最近受理过什么"，
 *        `actual` 才是"当前能做什么"。Bus-Off 期间两者会不一致，这不是 bug。
 */
typedef struct {
    Mode_Level actual;        /**< 当前实际模式；未知时为 @ref MODE_UNKNOWN。 */
    Mode_Level target;        /**< 最近一次成功受理的目标模式。 */
    Mode_Result result;       /**< 最近一次请求或恢复的结果。 */
    uint32_t   backoff_until; /**< 下一次允许尝试恢复的时刻。 */
    uint8_t    restarts;      /**< 本轮 Bus-Off 已执行的软重启次数。 */
    uint8_t    last_error;    /**< 最近读到的控制器错误态（0/1/2，255=读不到）。 */
    bool       busoff;        /**< 是否处于 Bus-Off 观测/恢复窗口。 */
    bool       degraded;      /**< 是否已降级（PASSIVE 或 BUSOFF）。 */
} CanSm_Status;

/**
 * @brief 校验配置与端口后初始化。
 * @param[in] cfg 按网络顺序排列的配置，元素个数为 @ref MODE_NET_COUNT。
 * @param[in] p   端口表；所有函数指针都必须非空。
 * @return @ref MODE_OK 表示成功；@ref MODE_INVALID 表示参数或配置不合法。
 */
Mode_Result CanSm_Init(const CanSm_Config cfg[MODE_NET_COUNT], const CanSm_Ports *p);

/**
 * @brief 受理一次通信模式请求（即 ComM 的 `ComM_Send` 端口）。
 *
 * @details 同步执行：`start`/`stop` 本身是阻塞且带超时的，因此这里**当场**
 *          出结果并立即回报，不留"在途"。HAL 成功 ⇒ 回报目标模式；
 *          HAL 失败 ⇒ 回报 `MODE_UNKNOWN` + `MODE_FAILED`（**不谎报已达目标**）。
 *
 * @param[in] net    网络索引，范围 0 至 @ref MODE_NET_COUNT − 1。
 * @param[in] target 目标模式；@ref MODE_SILENT 依赖板端提供 listen-only 端口。
 * @param[in] id     调用方的事务号，原样回传，用于让错网/迟到的确认无法命中。
 * @return @ref MODE_OK 表示已到达目标；@ref MODE_BUSY 表示尚未初始化；
 *         @ref MODE_UNSUPPORTED 表示板端没有 listen-only 能力；其余为执行失败。
 * @note   `MODE_SILENT` 与 `MODE_NO` 的区别：前者控制器仍在运行、能收帧，只是不发、
 *         也不产生 ACK；后者控制器停止，收发都没有。
 */
Mode_Result CanSm_Request(uint8_t net, Mode_Level target, uint32_t id);

/**
 * @brief 推进一轮 Bus-Off 观测与恢复，并上报实际可用性。
 * @param[in] now_ms 当前单调毫秒计数，允许回绕。
 * @note  单轮预算：每网最多一次错误态读取，**每轮最多执行一次软重启**，
 *        避免两网同时 Bus-Off 时一轮里叠加两次阻塞的 stop+start。
 */
void CanSm_MainFunction(uint32_t now_ms);

/**
 * @brief 取得某网络的只读状态快照。
 * @param[in] net 网络索引。
 * @return 未初始化或网络无效返回 NULL，否则返回模块所有的只读结构。
 */
const CanSm_Status *CanSm_GetStatus(uint8_t net);

#endif /* BCM_MODE_CANSM_H */
