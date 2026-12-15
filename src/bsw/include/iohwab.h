/**
 * @file    iohwab.h
 * @brief   本地 I/O 硬件抽象：采样、调理、质量、输出闭锁
 *
 * @details 依 [IO绑定与IoHwAb-RTE](../../../doc/bcm_frame/10-设计/IO绑定与IoHwAb-RTE.md) §6 与
 *          [T29a](../../../doc/bcm_frame/10-设计/T29a-本地IO与RTE后端.md) §3/§4/§6。
 *
 *          职责边界（**不可越界**）：
 *          | 层 | 做什么 | 不做什么 |
 *          |---|---|---|
 *          | `IoHwAb` | 采样、去抖、标定、质量判定、输出执行、**保护闭锁** | 不认识业务、不认识 CAN ID、不认识"哪个输入是解锁条件" |
 *          | `RTE` | 端口快照、仲裁、提交、结果可见 | 不采样、不去抖、不判故障 |
 *          | 业务 | 决定"何时需要解锁"、按 `recovery_policy` 调 @ref IoHwAb_ReauthorizeOutput | 不直接写 `hal_dio_*` |
 *
 * @section IOHWAB_LOCK 保护闭锁（T29a 评审 P0-1 的落地）
 *          功能规范 p45 §6.9.1：对地短路 → 立即熄灭 → **不再响应点亮请求** → 直到输入 ON→OFF→ON。
 *          仅靠"业务记得别写"不可靠（T13 的 APP 意图槽**永不过期**，下一轮仲裁会把旧 ON 重新写出去）。
 *          所以闭锁放在本模块：
 *
 *          - 检测到"强制安全"类故障 → 写安全值 + `latched=1` + `fault_generation++`；
 *          - 闭锁期间**所有** ON 请求被抑制（返回 @ref HAL_ERR_NOT_READY，`suppressed=1`）；
 *          - **允许**写 OFF（安全方向永远放行）；
 *          - 闭锁**跨任务、跨租期、跨 Suspend/Resume 有效**；只有 @ref IoHwAb_ReauthorizeOutput 能解除。
 *
 * @section IOHWAB_QUALITY 质量五态（与 RTE 统一枚举一一对应）
 *          - `INIT`：尚无成功发布（值=初始化值）
 *          - `VALID`：采样成功、未超龄、无错误（**不表示功能值正常** —— 比如标定越界仍是 VALID）
 *          - `STALE`：**有成功历史 + 当前无错误 + 已超龄**（值=最后一次成功样本）
 *          - `ERROR`：**当前仍成立的**采集/通信/调理故障（最后值仅供观察）
 *          - `DISABLED`：配置禁用
 *
 *          两条硬规则（评审要求）：
 *          1. 错误**不会**随等待时间变长降级成 `STALE`；
 *          2. 没有成功历史时，单纯超龄**不能**变成 `STALE`（只能是 `INIT` 或 `ERROR`）。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @ingroup bsw_io
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：三表驱动的采样/去抖/标定/质量 + 输出保护闭锁/代际/重新授权；DIRECT_* 直连路径 |
 * | V1.1.0 | 2026-10-30 | binbina | `iohwab_sample_t.last_error` 加宽为 16 位（8 位装不下 `-HAL_ERR_I2C_NACK` 以下的模块码，诊断会看到错值）；接入 MUX/EXP 路径 |
 * | V1.2.0 | 2026-10-30 | binbina | 组扫描调度：多通道同组按**轮转**服务（有界等待），新增 `IoHwAb_GetMuxStat` |
 */
#ifndef IOHWAB_H
#define IOHWAB_H

#include <stdbool.h>
#include <stdint.h>

#include "hal_comm.h"     /* hal_status_t */

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 本地 I/O 数据质量（与 `Rte_QualityType` 一一对应，映射在 RTE 采集处做） */
typedef enum {
    IOHWAB_Q_INIT = 0,     /**< 尚无成功发布（值 = 初始化值） */
    IOHWAB_Q_VALID = 1,    /**< 采样成功、未超龄、无错误（**不表示功能值正常**） */
    IOHWAB_Q_STALE = 2,    /**< 有成功历史、当前无错误、已超龄（值 = 最后成功样本） */
    IOHWAB_Q_ERROR = 3,    /**< 当前仍成立的采集/通信/调理故障 */
    IOHWAB_Q_DISABLED = 4, /**< 配置禁用 */
} iohwab_quality_t;

/** @brief 输出执行状态 */
typedef enum {
    IOHWAB_OUT_UNKNOWN = 0,   /**< 未执行过 / 状态不明 */
    IOHWAB_OUT_REQUESTED = 1, /**< 已受理，尚未确认执行 */
    IOHWAB_OUT_APPLIED = 2,   /**< 写接口已执行（**≠ 负载真动作**） */
    IOHWAB_OUT_LOCKED = 3,    /**< 保护闭锁中，普通 ON 被抑制 */
} iohwab_out_state_t;

/** @brief 一次采样的结果（**只读快照**，不含内部状态） */
typedef struct {
    int32_t  value;         /**< DI/DO：逻辑值 0/1；AI：工程量×1000（基准单位见配置 `cal_unit`） */
    uint8_t  quality;       /**< @ref iohwab_quality_t */
    uint8_t  reserved0;     /**< 对齐保留 */
    uint16_t last_error;    /**< 最近一次采集错误的平台码（0=无；`-HAL_ERR_*` 正值，诊断用） */
    uint32_t sampled_at_ms; /**< **最后一次成功**发布的时刻（失败不更新） */
    uint32_t seq;           /**< 成功发布计数（仅有新样本时 +1） */
} iohwab_sample_t;

/** @brief 一个输出的状态（**请求 / 执行 / 反馈分开**） */
typedef struct {
    uint8_t  state;             /**< @ref iohwab_out_state_t */
    uint8_t  diag;              /**< 0=无 1=对地短路 2=开路 3=内部（仅闭锁或器具有反馈时有效） */
    uint8_t  suppressed;        /**< 最近一次写是否被闭锁抑制 */
    uint8_t  reserved;          /**< 对齐保留 */
    uint16_t fault_generation;  /**< 闭锁代际：每次新故障 +1（业务用它区分新旧故障） */
    uint16_t reserved2;         /**< 对齐保留 */
    int32_t  applied_value;     /**< **已执行**的逻辑值（0/1）—— 序号看不出"强制安全值是否真写了" */
    uint32_t request_seq;       /**< 已受理的请求序号 */
    uint32_t applied_seq;       /**< 已确认执行的请求序号 */
    uint32_t forced_at_ms;      /**< 最近一次**故障事件**处理时刻（含 KEEP/关断失败；0=从未） */
    uint16_t last_error;        /**< 最近一次输出动作的错误码（0=成功；正数，`-HAL_ERR_*`） */
    uint16_t reserved3;         /**< 对齐保留 */
} iohwab_out_status_t;

/**
 * @brief 一个 MUX 组的扫描调度快照（命令面 `io mux` 用）
 *
 * @note  **只读诊断**。它存在的原因是"扫描是不是公平"从外部看不出来：
 *        只看某个信号 STALE，分不清是器件坏了、还是它一直没轮到。
 */
typedef struct {
    uint32_t rounds;        /**< 已完成的扫描作业数（选通→读齐算一次） */
    uint32_t defer;         /**< 本组让出（本轮没轮到）次数 */
    uint32_t served_at_ms;  /**< 最近一次完成时刻（0=从未） */
    uint8_t  last_ch;       /**< 最近完成的通道（0xFF=从未） */
    uint8_t  pick;          /**< 本周期选中的通道（0xFF=本周期无请求） */
    uint8_t  turn;          /**< 轮转指针（下个优先通道） */
    uint8_t  due_mask;      /**< 本周期到期的通道位图 */
} iohwab_mux_stat_t;

/** @brief 统计（命令面 `io stat` 用） */
typedef struct {
    uint32_t sampled;        /**< 采样成功次数（所有输入合计） */
    uint32_t sample_err;     /**< 采样失败次数 */
    uint32_t debounce_rej;   /**< 去抖未通过次数（电平变化但未稳定） */
    uint32_t stale;          /**< 判为 STALE 的次数（每次 MainFunction 命中计一次） */
    uint32_t sample_busy;    /**< 因 MUX 组正被其它通道占用而让出本轮的次数 */
    uint32_t write_req;      /**< 输出写**请求**次数（RTE 每次提交都算） */
    uint32_t writes;         /**< **真正写引脚**的次数（值没变时被短路） */
    uint32_t suppressed;     /**< 因闭锁被抑制的次数 */
    uint32_t write_err;      /**< 平台写失败次数 */
    uint32_t faults;         /**< 检测到故障次数（含注入） */
    uint32_t reauth;         /**< 重新授权次数 */
} iohwab_stats_t;

/**
 * @brief 初始化：校验三表 + 把输出写到安全值
 *
 * @return HAL_OK / HAL_ERR_PARAM（配置漂移）/ HAL_ERR_ALREADY_INIT
 * @retval HAL_ERR_PARAM 任一条配置漂移：route 越界、signal.route 越界、ID 重复、
 *         `period_ms == 0`（DI/AI）、`max_age_ms <= period_ms`、`cal_scale_den == 0`（AI）、
 *         **`diag_faults` 要求的诊断位在 `capability` 里找不到**（要求 ⊄ 能力）
 *
 * @note   **必须在 `Rte_Init` 之前调用**（合同 L1 修订：`Com → Sig → IoHwAb → Rte`）。
 *         顺序错了的表现是：RTE 装载的"已提交副本"与引脚实际电平不一致。
 * @note   初始化会**先把所有输出写成 `safe_value`**（上电安全），再开放给 RTE。
 *         所以业务第一次读到的输出状态是 `APPLIED`（安全值），不是 `UNKNOWN`。
 * @warning `diag_faults` 校验失败时**拒绝启动**，而不是"降级为不诊断"——
 *          假装有诊断比不启动更危险（故障时无人知道）。
 */
hal_status_t IoHwAb_Init(void);

/**
 * @brief 周期推进：按各信号 `period_ms` 采样、去抖、标定、更新质量与诊断
 *
 * @note  **有界运行**：每个信号每轮最多一次采样；不等待、不阻塞。
 * @note  由装配层独立挂表项，排在 `Com_MainFunction` 之后、`rte_task_*` 之前。
 *         理由：MUX/扩展器的采样是**事务**（母文档 §4），不能被"谁恰好读了端口"驱动。
 * @note  单上下文：只允许在主循环（或同一任务）调用，不可与 ISR 并发。
 */
void IoHwAb_MainFunction(void);

/**
 * @brief 读一次采样快照（**不触发采样、不阻塞、不碰引脚**）
 * @param[in]  signal_id 稳定逻辑 ID（`CFG_IO_SIG_*`）
 * @param[out] out       结果（非 NULL）
 * @return HAL_OK / HAL_ERR_NOT_INIT / HAL_ERR_PARAM（ID 不存在 / 方向不是输入 & 非输出 / out 为空）
 * @note   等价于母文档的 `ReadDigital` + `ReadAnalog`，按信号 `kind` 决定 `value` 值域。
 *         分成两个入口会让 RTE 的生成器按 dir 生成两套调用，而端口层是统一的 —— 故合并。
 */
hal_status_t IoHwAb_Read(uint16_t signal_id, iohwab_sample_t *out);

/**
 * @brief 提交一次输出请求（DIRECT_DOUT 同步执行）
 *
 * @param[in]  signal_id 稳定逻辑 ID（必须是 `CFG_IO_DIR_DO`）
 * @param[in]  value     逻辑值 0/1（**不是物理电平**；极性由 `active_high` 换算）
 * @param[out] suppressed 可为 NULL；非 NULL 时写入"本次是否因闭锁被抑制"
 * @return HAL_OK / HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_NOT_READY（闭锁，详见 @ref IOHWAB_LOCK）
 *
 * @note   **闭锁时只抑制 ON，不抑制 OFF**：安全方向永远放行。
 * @note   返回 `HAL_OK` 只表示**写接口已执行**（`applied_seq` 推进），
 *         **不表示负载已动作** —— 无反馈时无法证明灯真的亮了（母文档 §6）。
 * @note   未闭环控制的调用方（RTE）应把它映射成自己的错误码（`HAL_ERR_NOT_READY` → 闭锁）。
 */
hal_status_t IoHwAb_Write(uint16_t signal_id, int32_t value, bool *suppressed);

/**
 * @brief 读输出状态（请求 / 执行 / 反馈 / 闭锁代际）
 * @return HAL_OK / HAL_ERR_NOT_INIT / HAL_ERR_PARAM（ID 不存在或不是输出）
 */
hal_status_t IoHwAb_GetOutputStatus(uint16_t signal_id, iohwab_out_status_t *out);

/**
 * @brief 解除保护闭锁（**唯一的解除路径**）
 *
 * @param[in] signal_id 输出信号 ID
 * @return HAL_OK / HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_NOT_READY（当前无闭锁，无需授权）
 *
 * @note   谁调它、什么时候调，是**业务**的决定（按 `recovery_policy`：输入边沿 / 电源档位 /
 *         下次请求条件）。本模块不认识这些条件，只负责"授权后放行"。
 * @note   解除不清 `fault_generation`：业务可据此判断"这次是新故障还是上一次没处理干净"。
 * @warning 不要把它暴露成"诊断直达"（0x2F 类服务不得绕过业务直接解除）。
 */
/**
 * @brief 是否已成功初始化（供 Rte_Init 做后端就绪门槛）
 *
 * @return 1 = 已初始化且三表校验通过；0 = 未初始化
 *
 * @note   `Rte_Init` 看到本地端口就必须问这一句：装配表顺序正确不等于
 *         `IoHwAb_Init` 真的成功过（评审 P1-5）。
 */
uint8_t IoHwAb_IsReady(void);

hal_status_t IoHwAb_ReauthorizeOutput(uint16_t signal_id);

/** @brief 统计快照；@param[out] out 非 NULL */
void IoHwAb_GetStats(iohwab_stats_t *out);

/**
 * @brief **仅台架/命令面**：注入一次诊断事件，走真实的故障处理路径
 *
 * @param[in] signal_id 输出信号 ID
 * @param[in] diag      1=对地短路 2=开路
 * @return HAL_OK / HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_NOT_SUPPORTED（该信号无对应诊断要求）
 *
 * @note   注入的是"**检测到故障**"这个事件，不是直接改 `latched`：
 *         走 `on_fault()` 全路径（按 `diag_action_*` 强制安全 + 闭锁 + 代际++ + 计数）。
 *         这是评审要求的"从真实诊断事件的消费入口进入"。
 * @warning 它**不能**验证硬件检测与时延 —— 那只证明软件路径正确（见设计 §8）。
 */
hal_status_t IoHwAb_InjectFault(uint16_t signal_id, uint8_t diag);

/**
 * @brief 读某 MUX 组的扫描调度快照
 *
 * @param[in]  gid 组下标（cfg 表下标）
 * @param[out] out 快照（非 NULL）
 *
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_PARAM gid 越界 / out 为空 / 该工程没有 MUX 组
 */
hal_status_t IoHwAb_GetMuxStat(uint8_t gid, iohwab_mux_stat_t *out);

/** @brief 信号 ID → 表下标（找不到返回 0xFFFF；**查找属于逻辑，所以放在这里而不是 cfg**） */
uint16_t IoHwAb_FindById(uint16_t signal_id);

#ifdef __cplusplus
}
#endif

#endif /* IOHWAB_H */
