/**
 * @file uds.h
 * @brief T16a 参考 UDS 移植：移植自 ref/middleware_cva/uds/stack/uds.h，修改点：512 字节与完成状态。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V2.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 * | V1.1.0 | 2026-11-02 | binbina | 新增 UDS_NRC_* 常量与 Uds_DidSrcType；Uds_DidType 增加 src 字段 |
 * | V2.0.0 | 2026-11-03 | binbina | 根契约重写：签名返回 Uds_ResultType 可跨拍；服务表加会话/安全；对象加事务态 |
 */
#ifndef UDS_REF_H
#define UDS_REF_H
#include <stddef.h>
#include "uds_tp.h"
#include "uds_flash.h"

/* Q/FT R487 §9.14.3.5：ECU 的 maxNumberOfBlockLength **必须 ≥ 1 KB**，
 * 且该长度**包含 SID 与块序号 2 字节**。所以这里不是"够用就行"，
 * 而是不达标就会被测试仪按规范发来的 1 KB 块直接顶爆（CanTp 报 OVERFLOW）。
 * 512 → 1024 的代价：`s_uds[2]` 两个实例各 +512 B，合计 +1 KiB RAM。 */
#define UDS_MAX_PAYLOAD_SIZE (1024U)
#define UDS_SESSION_DEFAULT (1U)
#define UDS_SESSION_PROGRAMMING (2U)
#define UDS_SESSION_EXTENDED (3U)
#define UDS_REF_SEC_ATTEMPTS (3U)
#define UDS_REF_SEC_DELAY_MS (10000UL)

/**
 * @defgroup uds_ref_nrc 否定响应码（ISO 14229-1 Annex A 的本项目子集）
 * @brief 服务实现只准引用本组常量，禁止再写字面量
 * @details **为什么集中**：NRC 与《T16a-UDS合同补充》§5 的判据条目一一对应
 *          （H5 明确 0x7F 只用于"整条 SID 在当前会话不可用"，DID 级会话不满足
 *          必须回 0x31）。字面量散在 if 分支里时，这条对应关系只存在于人的记忆里，
 *          改规范时无人知道要动哪里；写成常量后，`grep UDS_NRC_` 就是判据清单。
 * @{
 */
#define UDS_NRC_GENERAL_REJECT             (0x10U) /**< 一般拒绝 */
#define UDS_NRC_SERVICE_NOT_SUPPORTED      (0x11U) /**< 服务不支持 */
#define UDS_NRC_SUB_FUNCTION_NOT_SUPPORTED (0x12U) /**< 子功能不支持或格式非法 */
#define UDS_NRC_INCORRECT_LENGTH           (0x13U) /**< 请求长度错误 */
#define UDS_NRC_RESPONSE_TOO_LONG          (0x14U) /**< 响应超出承载能力 */
#define UDS_NRC_BUSY_REPEAT_REQUEST        (0x21U) /**< 忙，可重试 */
#define UDS_NRC_CONDITIONS_NOT_CORRECT     (0x22U) /**< 条件不满足 */
#define UDS_NRC_REQUEST_OUT_OF_RANGE       (0x31U) /**< 请求超出范围 */
#define UDS_NRC_SECURITY_ACCESS_DENIED     (0x33U) /**< 安全访问拒绝 */
#define UDS_NRC_INVALID_KEY                (0x35U) /**< 密钥无效 */
#define UDS_NRC_EXCEEDED_ATTEMPTS          (0x36U) /**< 尝试次数超限 */
#define UDS_NRC_REQUIRED_TIME_DELAY        (0x37U) /**< 需要等待延时 */
#define UDS_NRC_RESPONSE_PENDING           (0x78U) /**< 响应挂起，稍后取结果 */
#define UDS_NRC_SERVICE_NOT_IN_SESSION     (0x7FU) /**< 服务在当前会话不可用（**不是** 0x11：那是"不认识这个服务"） */
#define UDS_NRC_GENERAL_PROGRAMMING_FAILURE (0x72U) /**< 通用编程失败：擦/写/校验任一步后端报错 */
#define UDS_NRC_REQUEST_SEQUENCE_ERROR     (0x24U) /**< 请求顺序错误（没开 0x34 就发 0x36 等） */
#define UDS_NRC_WRONG_BLOCK_SEQUENCE       (0x73U) /**< 块序号不连续 */
/** @} */ /* end of defgroup uds_ref_nrc */

/** @brief DID 载荷的数据来源
 * @details 取代早先"`bytes == NULL` 即动态"的约定。那个约定把"数据从哪来"
 *          编码成**指针的偶然为空**，读代码的人必须先知道 F186 长什么样才看得懂；
 *          且一旦给 F186 补上常量源（或换 DID 编号），判定条件就静默失效。
 *          现在来源是显式字段，缺省值 0 = 常量源，未声明的条目行为不变。
 */
typedef enum {
    UDS_DID_SRC_CONST   = 0U, /**< 由 @ref Uds_DidType.bytes 指向的不可变常量 */
    UDS_DID_SRC_SESSION = 1U  /**< 运行时镜像：返回当前已提交会话号 */
} Uds_DidSrcType;

typedef struct Uds_Object UdsType;
typedef struct {
    uint16_t did; /**< DID 编号。 */
    uint16_t length; /**< 固定载荷长度，1..509。 */
    uint8_t session_mask; /**< 按会话编号移位的许可位。 */
    uint8_t security; /**< 0 公开，1 level1。 */
    bool readable; /**< false 为不可读（当前无此配置，保留给写保护语义）。 */
    Uds_DidSrcType src; /**< 载荷来源；常量源必须同时给出 @ref bytes */
    const uint8_t *bytes; /**< 常量载荷；@ref src 为 SESSION 时忽略 */
} Uds_DidType;
/** @brief 服务执行阶段（只有跨拍服务会见到后两个值） */
typedef enum {
    UDS_OP_INITIAL = 0U, /**< 首次调用：校验参数、登记事务 */
    UDS_OP_PENDING = 1U  /**< 续调：接着做没做完的那部分，**参数与首次完全相同** */
} Uds_OpStatusType;
/* 刻意没有 CANCEL：本项目的中止路径是"会话回默认 / 重开 0x34"，
 * 释放动作统一走 uds_flash_t::abort —— 多一个枚举值而没有调用者，
 * 只会让下一个写服务的人以为"必须处理它"。 */

/**
 * @brief 服务返回值
 * @details 这三个值取代了"服务必须当场出响应"的旧约束。
 *          **老服务一律返回 UDS_RES_DONE**，行为与 V1.x 完全一致；
 *          新服务（0x34/0x36/0x37）可以返回后两个，把"没做完"如实告诉分发器。
 */
typedef enum {
    UDS_RES_DONE = 0U,    /**< 完成；响应已由服务通过 Uds_PositiveResponse / Uds_NegativeResponse 备好 */
    UDS_RES_PENDING = 1U, /**< 未完成；本拍**不发任何帧**，下拍以 UDS_OP_PENDING 再调 */
    UDS_RES_RCRRP = 2U    /**< 未完成；本拍必须发一帧 `7F <sid> 78`，下拍再调 */
} Uds_ResultType;

typedef struct {
    uint8_t sid; /**< 服务编号。 */
    uint8_t min_len; /**< 最小请求长度。 */
    bool sub_function; /**< 含 bit7 抑制标记。 */
    /** @brief 允许的会话位图（bit n = 会话 n）；**0 = 不在此层判**
     *  @details 老服务全部填 0：0x10 的"未解锁不能进编程会话"由服务自己回 0x33、
     *           0x22 的会话判定按 DID 逐条，这些都还在原来位置，行为不变。
     *           0x34/0x36/0x37 这类"仅编程会话"的服务在这里声明，由分发器统一拦成 0x7F。 */
    uint8_t session_mask;
    /** @brief 需要的最低安全等级；0 = 公开 */
    uint8_t security;
    /** @brief 服务体。可跨拍，见 @ref Uds_ResultType。 */
    Uds_ResultType (*service)(UdsType *obj, const uint8_t *msg, uint16_t len, Uds_OpStatusType op);
} Uds_ServiceType;

/**
 * @brief 0x34 / 0x36 / 0x37 共享的下载事务状态
 * @details 三个服务共用同一份状态，所以放在对象里而不是各自私藏：
 *          0x34 建立、0x36 递进、0x37 收尾，**任何一个环节丢了状态，另外两个就无从判断**。
 */
/** @brief @ref Uds_DownloadType.state 的取值 */
#define UDS_DL_IDLE   (0U) /**< 无下载事务 */
#define UDS_DL_ACTIVE (1U) /**< 0x34 已受理，等待 0x36/0x37 */

typedef struct {
    uint32_t address;   /**< 0x34 请求的起始地址 */
    uint32_t size;      /**< 0x34 请求的总长度 */
    uint32_t offset;    /**< 已确认写入的字节数 */
    uint16_t block_len; /**< 0x34 声明的最大块长（含 SID 与块序号 2 字节） */
    uint8_t bsc;        /**< 块序号：0x34 置 1，每块成功后 +1，0xFF 之后回 0x00 */
    uint8_t state;      /**< 0 = 空闲；1 = 下载中（等待 0x36/0x37） */
} Uds_DownloadType;
typedef struct {
    uint16_t p2Server_ms; /**< 仅响应参数，本轮不执行 P2 计时。 */
    uint16_t p2xServer_10ms; /**< 仅响应参数，单位 10 ms。 */
    uint16_t s3Server_ms; /**< 非默认会话空闲超时。 */
} Uds_ParamsType;
struct Uds_Object {
    bool active; /**< 初始化成功。 */
    uint8_t session; /**< 已提交会话。 */
    uint8_t securityLevel; /**< 已解锁等级。 */
    const Uds_ServiceType *service_table; /**< 静态服务表。 */
    uint16_t service_num; /**< 服务表长度。 */
    const Uds_DidType *did_table; /**< 静态 DID 表。 */
    uint16_t did_num; /**< DID 表长度。 */
    uds_tp_t tp; /**< 四函数传输端口。 */
    Uds_ParamsType params; /**< 会话参数快照。 */
    uint8_t payload[UDS_MAX_PAYLOAD_SIZE]; /**< 请求队列及响应工作区。 */
    uint16_t request_len; /**< 零表示无待处理请求。 */
    bool isFuncAddr; /**< 本请求功能寻址。 */
    bool suppressPosRsp; /**< 仅抑制正响应。 */
    bool waiting_tx; /**< 已受理响应，等待唯一终态和屏障。 */
    bool tx_done; /**< 收到匹配终态。 */
    bool tx_success; /**< 完整响应成功。 */
    uint8_t candidate_session; /**< 非零表示待提交会话。 */
    bool reset_pending; /**< 待提交真实复位。 */
    bool reset_ready; /**< 已通过响应成功与清退检查。 */
    uint32_t last_activity_ms; /**< S3 起点。 */
    uint32_t seed_state; /**< 实例独立的非零台架种子状态。 */
    bool seed_valid; /**< 当前挑战未消费。 */
    uint8_t failed_keys; /**< 连续失败次数，会话切换保留。 */
    bool delay_valid; /**< 延时有效，会话切换保留。 */
    uint32_t delay_started_ms; /**< 失败延时起点。 */
    uint32_t sec_bench_pass; /**< 直通成功次数。 */
    uint32_t tx_faults; /**< 发送拒绝或失败次数。 */

    /* ── 长事务（0x34/0x36/0x37 等跨拍服务） ── */
    bool txn_active; /**< 有未完成事务；期间 `Uds_RxIndication` 拒收新请求 */
    uint8_t txn_sid; /**< 事务所属 SID（发 0x78 用） */
    uint16_t txn_len; /**< 事务请求长度（请求体复用 @ref payload） */
    const Uds_ServiceType *txn_service; /**< 事务处理函数；NULL 表示无 */
    Uds_DownloadType download; /**< 下载事务状态 */
    const uds_flash_t *flash; /**< 存储后端；NULL 时 0x34/0x36/0x37 一律回 NRC 0x22 */
};

/** @brief 移植自 ref/middleware_cva/uds/stack/uds.c，修改点：移除 ISOTP/定时器。
 * @param[out] obj 非空独占对象，只能在无在途事务时初始化。
 * @param[in] params 非空参数；NULL 时对象保持不可用。
 */
void Uds_Init(UdsType *obj, const Uds_ParamsType *params);
/** @brief 绑定静态四函数端口；仅初始化后、无请求和在途时调用。
 * @return 参数或状态非法返回 false，保留原端口。
 */
bool Uds_BindTransport(UdsType *obj, const uds_tp_t *tp);
/** @brief 复制一条完整请求；len 为 1..512，data 非空。
 * @return 未初始化、忙或参数非法返回 false，不覆盖已有请求。
 */
bool Uds_RxIndication(UdsType *obj, const uint8_t *data, uint16_t len, bool is_func);
/** @brief 每拍有界推进；未初始化或未绑定时无操作，建议间隔不超过 5 ms。 */
void Uds_Run(UdsType *obj);
/** @brief 端口在任务中交付匹配令牌的唯一终态；无在途时忽略。 */
void Uds_TxConfirmation(UdsType *obj, bool success);
/** @brief 服务内部发送 1..512 字节正响应；抑制视为无需发送。
 * @return 复制受理或抑制返回 true，拒绝记故障并返回 false。
 */
bool Uds_PositiveResponse(UdsType *obj, const uint8_t *data, uint16_t len);
/** @brief 服务内部发送三字节 NRC；功能寻址按参考件过滤指定 NRC。
 * @return 复制受理或功能寻址抑制返回 true；失败记故障。
 */
bool Uds_NegativeResponse(UdsType *obj, uint8_t sid, uint8_t nrc);
/** @brief 绑定 0x34/0x36/0x37 的存储后端；只能在无在途事务时调用。
 * @return 参数非法或在途返回 false，保留原后端。
 * @note  传 NULL 是合法的（表示"本实例不支持下载"），此时三服务回 NRC 0x22 而非 0x11——
 *        0x11 = "我不认识这个服务"，0x22 = "认识但现在做不了"，对测试仪含义完全不同。
 */
bool Uds_SetFlashPort(UdsType *obj, const uds_flash_t *flash);
#endif
