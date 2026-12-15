/**
 * @file    rte.h
 * @brief   RTE 端口层：任务级输入快照 + 写意图/仲裁 + 唯一提交器
 *
 * @details 设计见 `doc/bcm_frame/10-设计/T13-RTE端口与快照.md`（V1.0），
 *          规范性合同见 `T13-合同冻结稿.md`。本文件只声明**接口与类型**，
 *          端口表/任务表/写者表是生成物（`rte_cfg.c/h`），端口读写包装与
 *          字段访问也是生成物（`rte_ext.c/h`）。
 *
 * @section RTE_WHY 为什么要有这一层
 *          `Sig_*` 是**整帧**接口：业务直接用会出现两个问题——
 *          ① 一个端口读一次就解包一次（386 信号 = 每轮 386 次 unpack）；
 *          ② 两个写者各自"读-改-整帧写回"会互相覆盖（丢更新）。
 *          本层把这两件事收口：**读走任务级快照**、**写走意图 + 唯一提交器**。
 *
 * @section RTE_READ 读路径（快照归属：按任务，不按端口）
 *          任务边界 `Rte_TaskBegin` → 对该任务消费的**每个绑定解包一次** →
 *          任务内所有端口读同一副本（零解包、零锁）→ `Rte_TaskEnd` 提交意图。
 *          "有没有新数据"看 @ref Rte_MetaType::seq；`cycle` 只表示任务第几次激活。
 *
 * @section RTE_WRITE 写路径（意图 + 仲裁）
 *          业务 `Rte_Write_*` 只写 **(端口, 写者)** 槽，不碰 `Sig` 影子；
 *          提交器从**所有仍有效候选**里选胜者（不是只看本轮 dirty），
 *          整帧校验通过才 `Sig_TxWrite`，最后按绑定策略 `Sig_TxRequest`。
 *          载荷提交成功但请求失败时状态是 @ref RTE_COMMIT_PAYLOAD_ONLY，
 *          **不回滚载荷**（Com/Sig 已更新，回滚只会造成影子与载荷不一致）。
 *
 * @warning 单上下文所有者：`Rte_*` 与 `Sig_*`/`Com_*` 必须同上下文
 *          （裸机主循环或**一个** RTOS 任务）。本层不提供跨任务无锁访问。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：按 T13 合同冻结稿实现接口（端口 uint16 / 6 类 kind / 任务快照 / (端口,写者) 意图槽 + 租期 / 五段错误状态） |
 *
 * @ingroup bsw_rte
 */
#ifndef RTE_H
#define RTE_H

#include <stdbool.h>
#include <stdint.h>

#include "cfg_sig.h"     /* cfg_sig_frame_u —— 快照/副本的统一存储类型 */

#ifdef __cplusplus
extern "C" {
#endif

/* ================================================================
 * 基础类型（冻结稿合同 1）
 * ================================================================ */

/** @brief 端口 ID（**必须** 16 位：386 信号会超过 255，见评审 P0-3） */
typedef uint16_t Rte_PortIdType;
/** @brief 任务 ID */
typedef uint16_t Rte_TaskIdType;
/** @brief 提交令牌（与提交结果关联；回绕按无符号比较） */
typedef uint32_t Rte_TicketType;

/** @brief 状态码 */
typedef enum {
    RTE_OK = 0,
    RTE_E_NOT_INIT = 1,          /**< 未初始化 */
    RTE_E_PARAM = 2,             /**< 参数非法（端口/任务越界、空指针） */
    RTE_E_CONTEXT = 3,           /**< 上下文错误（重入 Begin、活动期内 Commit） */
    RTE_E_STATE = 4,             /**< 状态错误（Suspend 中写入、重复 Init） */
    RTE_E_RANGE = 5,             /**< 值超出范围/枚举未定义 */
    RTE_E_NOT_REPRESENTABLE = 6, /**< milli 无法精确反算成 raw（合同 1.3.5） */
    RTE_E_ACQUIRE = 7,           /**< 本次快照采集失败（Sig_RxRead 失败） */
    RTE_E_NOT_ACTIVE = 8,        /**< 任务不在激活窗口内（End 之后读端口） */
    RTE_E_COMMIT = 9,            /**< 提交失败（见 Rte_CommitResultType） */
    RTE_E_CAPACITY = 10,         /**< 容量不足（意图槽/令牌回绕） */
    RTE_E_NOT_SUPPORTED = 11,    /**< 本版不支持（JOB/MODE 后端、输出组） */
    RTE_E_LOCKED = 12,           /**< 输出处于保护闭锁（本地端口）：ON 被抑制，须先重新授权 */
} Rte_StatusType;

/** @brief 写者角色（优先级 = 枚举值，越大越高；v1 只两级） */
typedef enum {
    RTE_WRITER_APP = 0,      /**< 业务（最低，命令面默认也走这里） */
    RTE_WRITER_OVERRIDE = 1, /**< 诊断/保护，**必须带租期**，到期自动回落 */
} rte_writer_role_t;

/** @brief 端口方向 */
typedef enum {
    RTE_DIR_RX = 0,
    RTE_DIR_TX = 1,
} rte_dir_t;

/** @brief 端口类型（显式声明，禁止由 DBC 特征推断；合同 1.2） */
typedef enum {
    RTE_KIND_ENUM_RAW = 0,   /**< DBC 原始码 + choices */
    RTE_KIND_BOOL = 1,       /**< 0/1 */
    RTE_KIND_COUNTER = 2,    /**< 原始码计数器 */
    RTE_KIND_BITSET = 3,     /**< 原始码位集合 */
    RTE_KIND_PHYS_MILLI = 4, /**< 物理值 ×1000 */
    RTE_KIND_RAW = 5,        /**< 其它整型量 */
} rte_port_kind_t;

/** @brief 接口类别（合同 9：为 T38 预留；v1 只实现 DATA） */
typedef enum {
    RTE_IF_DATA = 0,
    RTE_IF_JOB = 1,
    RTE_IF_MODE = 2,
} rte_interface_kind_t;

/** @brief 后端类别（v1 只实现 SIG） */
typedef enum {
    RTE_BACKEND_SIG = 0,
    RTE_BACKEND_IOHWAB = 1,
} rte_backend_kind_t;

/**
 * @brief 统一数据质量（**业务只用这个**；五态，T29a 引入）
 *
 * @note  `VALID` 只表示"来源样本满足采集与新鲜度要求"，**不表示功能值正常**：
 *        网络收到 `Fault(0x2)` / `Invalid(0x3)` 时质量仍是 `VALID`，由业务解释值语义。
 * @note  `STALE` = **有成功历史 + 当前无错误 + 已超龄**（值=最后一次成功样本）。
 * @note  `ERROR` = **当前仍成立的**采集/通信/调理故障；**不会**随等待时间变长降级成 `STALE`。
 * @note  没有成功历史时，单纯超龄**不是** `STALE`（是 `INIT` 或 `ERROR`）。
 */
typedef enum {
    RTE_Q_INIT = 0,     /**< 未获得有效来源样本（网络 NEVER / 本地未完首采），值=初始化值 */
    RTE_Q_VALID = 1,    /**< 来源样本合格（**值本身可能仍是 Fault/Invalid**） */
    RTE_Q_STALE = 2,    /**< 有成功历史、当前无错误、已超龄 */
    RTE_Q_ERROR = 3,    /**< 当前仍成立的故障（最后值仅供观察） */
    RTE_Q_DISABLED = 4, /**< 配置/管理禁用 */
} Rte_QualityType;

/**
 * @brief 一次端口读取的元信息
 * @note  `quality` 是**统一五态**（T29a 起不再原样透传 T12 三态）；
 *        `src_quality` 保留来源原始态（`sig_quality_t` / `iohwab_quality_t`），**仅诊断用**。
 * @note  `rx_at_ms` 的名称沿用：网络=接收观测时刻；本地=**最后一次成功采样**时刻。
 * @note  `seq` 由来源维护；判断"有没有新数据"只能看它（`cycle` 只是激活次数）。
 */
typedef struct {
    Rte_StatusType  status;      /**< 本端口本次采集结果 */
    Rte_QualityType quality;     /**< 统一五态（业务用） */
    uint8_t         src_quality; /**< 来源原始态（诊断用，业务不得依赖） */
    uint8_t         backend;     /**< @ref rte_backend_kind_t */
    uint32_t        rx_at_ms;    /**< 网络=接收时刻；本地=最后一次成功采样时刻 */
    uint32_t        seq;         /**< 来源新样本计数 */
    uint16_t        cycle;       /**< 任务激活次数（RTE 维护） */
} Rte_MetaType;

/**
 * @brief 本地输出的执行/诊断状态（**与数据质量分开**）
 * @note  短路/开路是"输出健康"结论，不能塞进端口的 `quality`（评审 P1-A）。
 * @note  `APPLIED` 只表示**写接口已执行**，不表示负载真的动作（无反馈时无法证明）。
 * @note  `applied_value` 是**已执行逻辑值**：`applied_seq` 是序号，闭锁时序号不动，
 *        只看序号会以为"没执行"（T29a R2）。
 */
typedef struct {
    uint8_t  state;             /**< 0=UNKNOWN 1=REQUESTED 2=APPLIED 3=LOCKED 4=NOT_SUPPORTED */
    uint8_t  diag;              /**< 0=无 1=对地短路 2=开路 3=内部 */
    uint8_t  suppressed;        /**< 最近一次写是否因闭锁被抑制 */
    uint8_t  reserved;          /**< 对齐保留 */
    uint16_t fault_generation;  /**< 故障**事件**计数（含 KEEP/重复注入），不是闭锁次数 */
    uint16_t reserved2;         /**< 对齐保留 */
    int32_t  applied_value;     /**< 已执行逻辑值（0/1） */
    uint32_t request_seq;       /**< 已受理的请求序号（含被抑制/写失败） */
    uint32_t applied_seq;       /**< 已确认执行的请求序号（同值去重也推进） */
    uint32_t forced_at_ms;      /**< 最近一次故障事件处理时刻（含 KEEP/关断失败；0=从未） */
    uint16_t last_error;        /**< 最近一次输出动作错误码（0=成功；正数 = -HAL_ERR_*） */
    uint16_t reserved3;         /**< 对齐保留 */
} Rte_OutputStatusType;

/** @brief 提交状态（合同 4.3） */
typedef enum {
    RTE_COMMIT_OK = 0,        /**< 载荷已提交，且（若需要）请求已受理 */
    RTE_COMMIT_PAYLOAD_ONLY = 1, /**< 载荷已提交，但请求失败（事件没发出去） */
    RTE_COMMIT_FRAME_REJECT = 2, /**< 整帧校验失败（见 failed_port） */
    RTE_COMMIT_WRITE_REJECT = 3, /**< Sig_TxWrite 拒绝（见 write_rc） */
    RTE_COMMIT_NO_INTENT = 4,    /**< 本轮无需提交（不是错误） */
} Rte_CommitStateType;

/** @brief 一次提交的结果（按绑定） */
typedef struct {
    Rte_CommitStateType state;       /**< 见上 */
    Rte_PortIdType      failed_port; /**< FRAME_REJECT 时第一个越界端口；否则 0xFFFF */
    uint16_t            payload_seq; /**< 成功提交计数（仅 OK/PAYLOAD_ONLY 递增） */
    int32_t             write_rc;    /**< Sig_TxWrite 返回值（HAL_*） */
    int32_t             request_rc;  /**< Sig_TxRequest 返回值；未请求时为 0x7FFFFFFF */
} Rte_CommitResultType;

/** @brief 端口级计数（命令面 `rte stat` 用） */
typedef struct {
    uint32_t rejected;       /**< L1 写接口拒绝次数 */
    uint32_t bad_lease;      /**< 租期参数非法次数 */
    uint32_t commit_ok;      /**< 提交成功次数 */
    uint32_t commit_fail;    /**< 提交失败次数（帧拒绝/写拒绝） */
    uint32_t request_reject; /**< 请求被拒次数 */
} Rte_PortStatType;

/* ================================================================
 * 生命周期（合同 L1~L5）
 * ================================================================ */

/** @brief 初始化：必须在 Sig_Init 之后、任务开放之前，且只成功一次 */
Rte_StatusType Rte_Init(void);
/** @brief 受控停机：拒新写入、清未提交意图、快照失效；不动 Com 待发载荷 */
Rte_StatusType Rte_Suspend(void);
/** @brief 恢复：允许写入，下次 Begin 重建快照（generation++） */
Rte_StatusType Rte_Resume(void);

/* ================================================================
 * 任务边界（合同 2）
 * ================================================================ */

/** @brief 任务开始：对该任务消费的每个绑定解包一次，构造并发布快照 */
Rte_StatusType Rte_TaskBegin(Rte_TaskIdType task);
/** @brief 任务结束：提交本任务相关的写意图 */
Rte_StatusType Rte_TaskEnd(Rte_TaskIdType task);

/**
 * @brief 放弃本轮提交，并**清空全部意图槽**（快照同时失效）
 *
 * @details 语义（2026-11-01 钉死，U2 评审 A7）：
 *          - 本轮**不提交**：不写 Sig、不调 PduR；
 *          - **所有**意图槽置无效，**包括此前轮次已成功提交过的 OVERRIDE**；
 *          - 快照代际失效，下一次 `Rte_TaskBegin` 重建。
 *
 * @warning 这**不是**"回滚到本轮开始前"。清掉已提交的 OVERRIDE 会让该端口回落到
 *          APP 值；若 APP 槽也被清，则该端口无候选、保持最后一次已提交值。
 *          需要"只撤销本轮"的语义时**不能**用本函数。
 *
 * @note 为什么不做真回滚：意图槽保存的是"该写者最后一次写的值"，不是"本轮值"。
 *       精确回滚要在 Begin 时为每个槽存旧值（+`CFG_RTE_WRITER_NUM × 8` 字节），
 *       还要处理"本轮多次写"；而当前**全仓无调用方**（除本声明外零引用）。
 *       等真有调用方且确实需要回滚时再加 `Rte_TaskRollback`，
 *       不要改本函数的语义（会静默改变已有调用方行为）。
 *
 * @param task 必须是当前已 Begin 且未 End 的任务
 * @retval RTE_OK 成功
 * @retval RTE_E_NOT_INIT 未初始化
 * @retval RTE_E_CONTEXT 未 Begin 或任务不匹配
 */
Rte_StatusType Rte_TaskAbort(Rte_TaskIdType task);

/** @brief 后台推进：扫描过期租期并回落（必须在主循环周期调用） */
void Rte_MainFunction(void);

/* ================================================================
 * 端口访问（由生成包装调用；业务只用 rte_ext.h 里的类型化函数）
 * ================================================================ */

/**
 * @brief 取端口对应的快照帧与元信息
 * @param[in]  port  端口 ID
 * @param[out] frame 快照帧（**只读**；调用方不得保存跨任务使用）
 * @param[out] meta  元信息（可为 NULL）
 * @return RTE_OK / RTE_E_NOT_ACTIVE / RTE_E_ACQUIRE / RTE_E_PARAM / RTE_E_NOT_INIT
 */
Rte_StatusType Rte_SnapshotOf(Rte_PortIdType port, const cfg_sig_frame_u **frame,
                              Rte_MetaType *meta);

/**
 * @brief 读一个本地（IOHWAB）输入端口的任务快照（由生成包装调用）
 *
 * @note  与网络端口的差别：**采集失败仍返回 `RTE_OK`**，失败通过
 *        `meta->quality == RTE_Q_ERROR` 与 `meta->status == RTE_E_ACQUIRE` 表达。
 *        理由：业务必须能读到"这个输入坏了"并进保护，而不是读不到（合同 L8）。
 */
Rte_StatusType Rte_LocalRead(Rte_PortIdType port, int32_t *value, Rte_MetaType *meta);

/**
 * @brief 读本地输出端口的执行/诊断状态（**业务不得直接调 `IoHwAb_*`**）
 * @param[in]  port 端口 ID（必须是 `backend=IOHWAB` 且 `dir=TX`）
 * @param[out] out  状态（非 NULL）
 * @return RTE_OK / RTE_E_NOT_INIT / RTE_E_PARAM / RTE_E_NOT_SUPPORTED（端口不是本地输出）
 * @note   与 @ref Rte_MetaType::quality **分开**：这里是"输出健康"，那里是"数据质量"。
 */
Rte_StatusType Rte_GetOutputStatus(Rte_PortIdType port, Rte_OutputStatusType *out);

/**
 * @brief 解除本地输出的保护闭锁（**唯一解除路径**；业务按 `recovery_policy` 决定何时调）
 * @param[in] port 端口 ID（必须是 `backend=IOHWAB` 且 `dir=TX`）
 * @return RTE_OK / RTE_E_NOT_INIT / RTE_E_PARAM / RTE_E_LOCKED（当前无闭锁，无需授权）
 * @warning 诊断服务（0x2F 类）**不得**直接调它，必须经业务的功能保护状态机。
 */
Rte_StatusType Rte_ReauthorizeOutput(Rte_PortIdType port);

/** @brief 令牌的 backend 位：0=网络 txb，1=本地输出端口（T29a） */
#define RTE_TICKET_LOCAL_BIT   (0x80000000U)
/** @brief 从令牌取结果槽下标 */
#define RTE_TICKET_INDEX(t)    ((t) & 0x7FFFFFFFU)

/**
 * @brief 提交一个写意图（只记意图，不写帧）
 * @param[in]  port     端口 ID（必须是 TX）
 * @param[in]  value    业务值（按端口 kind 解释：raw 或 milli）
 * @param[in]  role     写者角色（APP / OVERRIDE）
 * @param[in]  lease_ms 租期（ms）；OVERRIDE 必须 >0，APP 忽略
 * @param[out] ticket   令牌（可为 NULL）
 * @return RTE_OK / RTE_E_RANGE / RTE_E_NOT_REPRESENTABLE / RTE_E_STATE（挂起中）/
 *         RTE_E_PARAM（端口非法/角色未登记）/ RTE_E_CAPACITY
 */
Rte_StatusType Rte_WritePort(Rte_PortIdType port, int32_t value, uint8_t role,
                             uint32_t lease_ms, Rte_TicketType *ticket);

/**
 * @brief 诊断读：不受激活窗口限制（命令面 `rte read` 用）
 * @note  读的是**最近一次快照**，不是"现在去收一帧"；任务从没跑过时返回
 *        @ref RTE_E_NOT_ACTIVE。业务代码**不得**用它绕过任务边界。
 */
Rte_StatusType Rte_DiagRead(Rte_PortIdType port, int32_t *value, Rte_MetaType *meta);

/** @brief 立即提交一次（仅在无活动激活时允许；否则 RTE_E_CONTEXT） */
Rte_StatusType Rte_Commit(void);

/** @brief 按令牌查提交结果 */
Rte_StatusType Rte_GetWriteResult(Rte_TicketType ticket, Rte_CommitResultType *out);

/** @brief 读端口/绑定统计 */
Rte_StatusType Rte_GetPortStat(Rte_PortIdType port, Rte_PortStatType *out);
/** @brief 读某个 TX 绑定的最近一次提交结果（下标 = 生成物 CFG_RTE_TXB_*） */
Rte_StatusType Rte_GetBindingResult(uint16_t txb, Rte_CommitResultType *out);

/** @brief 最近一次提交的 generation（诊断用） */
uint16_t Rte_Generation(void);

#ifdef __cplusplus
}
#endif

#endif /* RTE_H */
