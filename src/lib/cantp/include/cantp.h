/**
 * @file cantp.h
 * @brief CanTp 配置、能力、事实与分段控制接口。
 * @details T14 V0.6 项目接口；同一通信任务串行调用，不承诺 AUTOSAR 签名兼容。
 * @author binbina
 * @version V1.1.1
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 根据冻结合同建立公开类型与接口声明 |
 * | V1.1.0 | 2026-10-30 | binbina | 按 V0.6 补齐类型、容量和接口文档 |
 * | V1.1.1 | 2026-10-30 | binbina | 更新分段支持范围及首帧提交说明 |
 */
#ifndef CANTP_H
#define CANTP_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "cantp_cap.h"

typedef uint16_t cantp_instance_id_t;
typedef uint16_t cantp_npdu_id_t;
typedef uint16_t cantp_sdu_id_t;
typedef enum {
    CANTP_RET_OK = 0, /**< 受理成功（**不代表已发出**） */
    CANTP_RET_BUSY, /**< 该槽已有事务，或下层占用未清退 */
    CANTP_RET_PARAM, /**< 参数或配置非法 */
    CANTP_RET_NO_RESOURCE, /**< 租约/缓冲申请被拒（无资源） */
    CANTP_RET_OVERFLOW, /**< 长度超该槽 max_sdu */
    CANTP_RET_NOT_INIT, /**< 未初始化 */
    CANTP_RET_NOT_READY, /**< 已初始化但当前不可用（准备超时等） */
    CANTP_RET_ALREADY_INIT, /**< 重复初始化 */
    CANTP_RET_NOT_SUPPORTED, /**< 适配器不支持的请求 */
    CANTP_RET_NO_DATA, /**< 无数据可发；或该槽没有活动事务 */
    CANTP_RET_LOWER_FAIL /**< 下层明确失败，事务未建立 */
} cantp_ret_t;
typedef enum {
    CANTP_DIR_RX, /**< 接收槽（本端收数据） */
    CANTP_DIR_TX, /**< 发送槽（本端发数据） */
} cantp_direction_t;
typedef enum {
    CANTP_LOWER_OK, /**< 成功确认 */
    CANTP_LOWER_FAILED, /**< 失败（错误帧/位错/控制器停机/驱动拒绝） */
    CANTP_LOWER_CANCELLED, /**< 被取消（含"请求已不存在"） */
} cantp_lower_code_t;
typedef struct {
    cantp_lower_code_t code; /**< 归一化类别（核心**只按此**分支，不看原始码） */
    int32_t            native_code; /**< 下层原始码，仅透传 */
} cantp_lower_result_t;
typedef enum {
    CANTP_CANCEL_EXTERNAL, /**< 上层主动取消 */
    CANTP_CANCEL_DISABLED, /**< 配置被禁用（路由关闭等） */
    CANTP_CANCEL_SHUTDOWN /**< 停机/复位准备 */
} cantp_cancel_cause_t;
typedef enum {
    CANTP_REASON_NONE = 0, /**< 尚无终态 */
    CANTP_REASON_OK, /**< 唯一成功终态 */
    CANTP_REASON_CANCELLED, /**< 被取消，配 cancel_cause 区分来源 */
    CANTP_REASON_TIMEOUT_AS, /**< N_As：数据帧未被确认 */
    CANTP_REASON_TIMEOUT_AR, /**< N_Ar：FC 未被确认 */
    CANTP_REASON_TIMEOUT_BS, /**< N_Bs：等对端流控超时 */
    CANTP_REASON_TIMEOUT_CR, /**< N_Cr：等对端连续帧超时 */
    CANTP_REASON_PREPARE_TIMEOUT, /**< 本地准备（取数/构造）超预算 */
    CANTP_REASON_LOWER_FAILURE, /**< 下层明确失败 */
    CANTP_REASON_RX_LOSS, /**< 接收路径丢帧（loss 世代变化） */
    CANTP_REASON_WRONG_SN, /**< 连续帧序号错 */
    CANTP_REASON_INVALID_PDU, /**< 帧格式非法（PCI/长度/DLC） */
    CANTP_REASON_INVALID_FS, /**< 收到的流控状态非法 */
    CANTP_REASON_WAIT_LIMIT, /**< FC.WAIT 次数超限 */
    CANTP_REASON_BUFFER_REJECT, /**< 缓冲申请被上层明确拒绝 */
    CANTP_REASON_BUFFER_FAILURE, /**< 缓冲预留/写入失败（非拒绝类） */
    CANTP_REASON_UNEXPECTED_PDU, /**< 不合时宜的 PDU（如无事务时的 CF） */
    CANTP_REASON_SCHEDULE_OVERRUN /**< 调度超预算（H/R/D 违约） */
} cantp_reason_t;
typedef struct {
    cantp_instance_id_t instance; /**< 实例编号；实际表下标 */
    cantp_sdu_id_t      sdu; /**< 模块内唯一 SDU 编号，等于表下标 */
    cantp_direction_t   direction; /**< 方向，必须与配置匹配 */
    uint32_t            generation; /**< 事务世代，新事务递增 */
} cantp_sdu_ref_t;
typedef struct {
    cantp_reason_t       reason; /**< 终态原因；NONE 表示尚无终态 */
    cantp_cancel_cause_t cancel_cause; /**< 仅 CANCELLED 时有效 */
    cantp_lower_result_t lower; /**< 归一化下层结果 */
    uint32_t             built; /**< 已构造或解析载荷字节数 */
    uint32_t             committed; /**< 已提交下层或完整写入上层的载荷字节数 */
    uint32_t             confirmed; /**< 成功确认的载荷字节数；RX 恒为 0 */
    bool                 lower_quiescent; /**< 下层无本事务占用才为真；取消返回不构成屏障 */
} cantp_result_t;
typedef struct {
    cantp_instance_id_t instance; /**< 实例编号；实际表下标 */
    cantp_npdu_id_t     npdu; /**< 实例内 N-PDU 编号，不能为 NONE */
    uint32_t            frame_token; /**< 核心分配；适配器原样回灌，不能代替清退屏障 */
    const uint8_t      *data; /**< 借用数据；仅本次调用有效 */
    uint8_t             len; /**< 本段载荷长度或帧长，单位字节 */
} cantp_npdu_request_t;
typedef struct {
    uint32_t off; /**< 从 SDU 第 0 字节起算，不含 PCI 与地址 */
    uint32_t len; /**< 本段载荷长度或帧长，单位字节 */
    const uint8_t *data; /**< 借用数据；仅本次调用有效 */
} cantp_rx_chunk_t;
typedef struct {
    uint32_t off; /**< 从 SDU 第 0 字节起算，不含 PCI 与地址 */
    uint32_t len; /**< 本段载荷长度或帧长，单位字节 */
    uint8_t       *data; /**< 借用数据；仅本次调用有效 */
} cantp_tx_chunk_t;
typedef struct {
    uint16_t code; /**< 归一化类别或事件码；不解释原始码 */
    cantp_sdu_ref_t ref; /**< 事务身份与世代 */
    uint32_t value; /**< 事件附加值，含义见事件码 */
} cantp_event_t;
/** 普通寻址，无地址字节。 */
#define CANTP_ADDR_NORMAL      (0U)
/** 冻结的寻址格式或目标地址类别。 */
#define CANTP_ADDR_EXTENDED    (1U)
/** 冻结的寻址格式或目标地址类别。 */
#define CANTP_TA_PHYSICAL      (0U)
/** 冻结的寻址格式或目标地址类别。 */
#define CANTP_TA_FUNCTIONAL    (1U)
typedef struct {
    uint16_t sdu; /**< 模块内唯一 SDU 编号，等于表下标 */
    uint16_t instance; /**< 实例编号；实际表下标 */
    uint16_t data_npdu; /**< 本方向数据帧编号 */
    uint16_t fc_npdu; /**< 反方向 FC 编号；无此职责填 NONE */
    uint8_t  direction; /**< 方向，必须与配置匹配 */
    uint8_t  address_format; /**< NORMAL 或 EXTENDED */
    uint8_t  ta_type; /**< 物理或功能寻址 */
    uint8_t  data_addr_byte; /**< 扩展地址：RX 匹配数据，TX 编码数据；NORMAL 必须为 0 */
    uint8_t  fc_addr_byte; /**< 扩展地址：RX 编码 FC，TX 匹配 FC；NORMAL 必须为 0 */
    uint8_t  padding; /**< 首版固定为 1，发送补齐 8 字节 */
    uint8_t  bs; /**< 首版固定为 8 */
    uint8_t  stmin_code; /**< 合法编码 00..7F 或 F1..F9 */
    uint8_t  wft_max; /**< 首版固定为 1 */
    uint8_t  timing; /**< 时间 profile 表下标 */
    uint16_t max_sdu; /**< 载荷上限；1..SF 上限或 8..4098 */
} cantp_nsdu_cfg_t;
typedef struct {
    uint16_t instance; /**< 实例编号；实际表下标 */
    uint16_t first_nsdu; /**< 连续区间的起始下标 */
    uint16_t nsdu_num; /**< 实际条目数 */
    uint8_t  network; /**< 通用网络号，仅记录归属 */
    uint8_t  controller; /**< 通用控制器号，仅记录归属 */
} cantp_instance_cfg_t;
typedef struct {
    uint32_t t_ms; /**< Main 最大间隔，单位 ms */
    uint32_t h_ms; /**< 下层服务最大间隔，单位 ms */
    uint32_t q_ms; /**< 时基误差，单位 ms */
    uint32_t q_budget_ms; /**< 排队预算，允许 0，单位 ms */
    uint32_t a_ms; /**< 硬件完成预算，单位 ms */
    uint32_t c_ms; /**< 确认交付预算，单位 ms */
    uint32_t r_ms; /**< 本地接收分发预算，单位 ms */
    uint32_t r_peer_ms; /**< 对端接收处理预算，单位 ms */
    uint32_t n_as_ms; /**< 数据确认监督，单位 ms */
    uint32_t n_ar_ms; /**< FC 确认监督；无 FC TX 可为 0，单位 ms */
    uint32_t n_bs_ms; /**< 等待 FC 监督，单位 ms */
    uint32_t n_cr_ms; /**< 等待 CF 监督，单位 ms */
    uint32_t prepare_ms; /**< 本地准备预算，单位 ms */
    uint32_t fc_ms; /**< FC 准备预算，单位 ms */
    uint32_t peer_n_bs_ms; /**< 对端 N_Bs，禁止 0，单位 ms */
    uint32_t peer_n_cr_ms; /**< 对端 N_Cr，禁止 0，单位 ms */
    uint32_t block_budget_ms; /**< 整块预算，本阶段不参与可行性判定，单位 ms */
    uint32_t drain_ms; /**< 清退期限，必须大于 0 且不小于 H+C，单位 ms */
} cantp_timing_cfg_t;
typedef struct {
    const cantp_instance_cfg_t *instances; /**< 不可变实例表，关闭前有效 */
    uint16_t                    instance_num; /**< 实际实例数 */
    const cantp_nsdu_cfg_t     *nsdus; /**< 不可变 SDU 表，关闭前有效 */
    uint16_t                    nsdu_num; /**< 实际条目数 */
    const cantp_timing_cfg_t   *timings; /**< 不可变时间表，关闭前有效 */
    uint16_t                    timing_num; /**< 实际时间 profile 数 */
} cantp_cfg_t;
typedef enum {
    CANTP_ST_OFF = 0, /**< 未初始化/已关闭 */
    CANTP_ST_IDLE, /**< 空闲（本方向无事务） */
    CANTP_ST_READY, /**< 可构造并提交下一帧（TX） */
    CANTP_ST_PENDING, /**< 已提交下层，等确认（数据帧或 FC） */
    CANTP_ST_WAIT_FC, /**< 等对端流控（TX） */
    CANTP_ST_WAIT_STMIN, /**< 等发送资格时刻（STmin 未到） */
    CANTP_ST_FC_READY, /**< 准备发 FC（RX） */
    CANTP_ST_FC_PENDING, /**< FC 已提交，等确认（RX） */
    CANTP_ST_WAIT_CF, /**< 等连续帧（RX） */
    CANTP_ST_DRAIN, /**< 停止新增，屏障尚未成立 */
    CANTP_ST_QUARANTINED /**< 隔离旧占用，禁止复用 */
} cantp_state_t;
typedef struct {
    cantp_state_t state; /**< 当前状态 */
    uint8_t  active; /**< 1 表示已建立且未终结的事务 */
    uint8_t  quarantined; /**< 1 表示禁止复用旧占用 */
    uint8_t  first_frame_acked; /**< 首个响应帧成功确认才为 1 */
    uint8_t  lower_busy; /**< 1 表示存在在途请求 */
    uint8_t  lower_quiescent; /**< 下层无本事务占用才为真；取消返回不构成屏障 */
    uint32_t generation; /**< 事务世代，新事务递增 */
    uint32_t built; /**< 已构造或解析载荷字节数 */
    uint32_t committed; /**< 已提交下层或完整写入上层的载荷字节数 */
    uint32_t confirmed; /**< 成功确认的载荷字节数；RX 恒为 0 */
    uint32_t first_acked_at_ms; /**< 首帧成功确认观测时刻，单位 ms */
    uint32_t deadline_at_ms; /**< 失败监督时刻，允许为 0，不用于发送资格 */
    uint8_t  deadline_valid; /**< 1 才表示 deadline 有效 */
    cantp_reason_t last_reason; /**< 最近一次终态原因 */
} cantp_channel_status_t;
typedef enum {
    CANTP_EV_NONE = 0, /**< 占位 */
    CANTP_EV_TX_STARTED, /**< 事务建立（value = 总长） */
    CANTP_EV_TX_DONE, /**< value 为 confirmed；成败仍看 reason */
    CANTP_EV_RX_STARTED, /**< 收到首帧（value = 总长；SF 也发） */
    CANTP_EV_RX_DONE, /**< value 为 committed；成败仍看 reason */
    CANTP_EV_TIMEOUT, /**< 超时（value = cantp_reason_t） */
    CANTP_EV_LOWER_FAIL, /**< 下层拒绝（value = 原始码，按模 2^32） */
    CANTP_EV_LOSS, /**< 丢帧世代变化（value = loss_epoch） */
    CANTP_EV_QUARANTINED, /**< 进入隔离（value = 0） */
    CANTP_EV_BUDGET_OVERRUN, /**< 任一预算违约（value = 观测间隔 ms） */
    CANTP_EV_UNEXPECTED_FRAME /**< 不合时宜/非法帧（value = PCI 类型） */
} cantp_event_code_t;
typedef struct {
    cantp_instance_id_t instance; /**< 实例编号；实际表下标 */
    cantp_npdu_id_t     npdu; /**< 实例内 N-PDU 编号，不能为 NONE */
    const uint8_t      *data; /**< 借用数据；仅本次调用有效 */
    uint8_t             len; /**< 本段载荷长度或帧长，单位字节 */
    uint32_t            rx_at_ms; /**< 接收观测时刻，非回调执行时刻 */
    uint32_t            loss_epoch; /**< 事件所属真实丢帧世代 */
} cantp_rx_event_t;
typedef struct {
    cantp_instance_id_t instance; /**< 实例编号；实际表下标 */
    cantp_npdu_id_t     npdu; /**< 实例内 N-PDU 编号，不能为 NONE */
    uint32_t            frame_token; /**< 核心分配；适配器原样回灌，不能代替清退屏障 */
    cantp_lower_result_t result; /**< 真实下层终态 */
    uint32_t            observed_at_ms; /**< 与 now_ms 同域的观测时刻 */
} cantp_confirm_event_t;
typedef struct {
    void *user; /**< 适配器私有上下文 */
    cantp_ret_t (*npdu_send)(void *user,
        const cantp_npdu_request_t *request); /**< 复制后受理；拒绝无在途；禁止同步回调 */
    uint32_t (*now_ms)(void *user); /**< 回绕 ms 时钟，与所有观测时刻同域 */
    uint32_t (*rx_loss_epoch)(void *user, cantp_instance_id_t instance); /**< 原子一致读取真实世代；读取不清零 */
    cantp_ret_t (*sdu_reserve)(void *user, const cantp_sdu_ref_t *ref,
                               uint32_t total, uint32_t *capacity); /**< RX 整容量预留；失败无租约 */
    cantp_ret_t (*sdu_write)(void *user, const cantp_sdu_ref_t *ref,
                             const cantp_rx_chunk_t *chunk); /**< 完整写入；off 与 len 均为载荷范围 */
    cantp_ret_t (*tx_acquire)(void *user, const cantp_sdu_ref_t *ref,
        uint32_t total); /**< TX 获取不可变源租约；失败不建立事务 */
    cantp_ret_t (*sdu_read)(void *user, const cantp_sdu_ref_t *ref,
                            const cantp_tx_chunk_t *chunk); /**< 读取已租约载荷；失败不重试 */
    void (*sdu_done)(void *user, const cantp_sdu_ref_t *ref,
                     const cantp_result_t *result); /**< 唯一终态出口，同时归还租约；不得重入 */
    void (*event)(void *user, const cantp_event_t *event); /**< 可选 O(1) 事件出口，不阻塞且不影响结果 */
} cantp_port_t;

/**
 * @brief 校验配置并建立模块；失败不进入可用态。
 * @param[in] cfg 非空不可变配置，表及对象必须持续有效至关闭。
 * @param[in] port 非空能力表；event 可空，其余回调必填；对象持续有效至关闭。
 * @retval CANTP_RET_OK 建立成功。
 * @retval CANTP_RET_ALREADY_INIT 已初始化，原状态不变。
 * @retval CANTP_RET_PARAM 配置或回调无效。
 */
cantp_ret_t cantp_init(const cantp_cfg_t *cfg, const cantp_port_t *port);
/**
 * @brief 取得源租约并立即尝试提交 SF 或 FF；OK 不表示已确认。
 * @param[in] sdu 实际配置的 TX 编号。
 * @param[in] total 1..max_sdu 字节载荷，不含地址及 PCI。
 * @retval CANTP_RET_OK 事务**仍在推进**（已接管租约；或下层 BUSY、保留 READY 等下轮重试）。
 * @retval CANTP_RET_NOT_INIT 未初始化或已停机。
 * @retval CANTP_RET_PARAM 编号、方向非法或 total 为 0。
 * @retval CANTP_RET_OVERFLOW 超出配置容量。
 * @retval CANTP_RET_BUSY 旧事务或下层占用未清退。
 * @retval CANTP_RET_NO_RESOURCE 获取源租约失败，未建立事务。
 * @retval CANTP_RET_NOT_READY 源未就绪，未建立事务。
 * @retval CANTP_RET_NO_DATA 无源数据，未建立事务。
 * @retval CANTP_RET_NOT_SUPPORTED 源适配器不支持请求，未建立事务。
 * @retval CANTP_RET_ALREADY_INIT 源适配器返回此拒绝码，未建立事务。
 * @retval CANTP_RET_LOWER_FAIL 源适配器返回此拒绝码，未建立事务。
 * @note tx_acquire 的任何非 OK 原码原样返回，**不调用** sdu_done（事务未建立）。
 * @warning **返回值非 OK 时，`sdu_done` 可能已经在本函数内被调用**（取数失败、准备超时、
 *          下层非 BUSY 拒绝这三条路径会立即终结）。也就是说上层必须接受"终态早于返回值到达"
 *          这一种重入；不能假设"先拿到返回值、再收回调"。返回 OK 才是"此刻仍在飞"。
 */
cantp_ret_t cantp_transmit(cantp_sdu_id_t sdu, uint32_t total);
/**
 * @brief 终结 TX 事务并停止新增；返回 OK 不代表下层清退。
 * @param[in] sdu 实际配置的 TX 编号。
 * @param[in] cause EXTERNAL、DISABLED 或 SHUTDOWN。
 * @retval CANTP_RET_OK 已通知唯一取消终态，屏障须查询状态。
 * @retval CANTP_RET_NOT_INIT 未初始化。
 * @retval CANTP_RET_PARAM 编号、方向或原因非法。
 * @retval CANTP_RET_NO_DATA 没有活动事务，包括重复取消。
 */
cantp_ret_t cantp_cancel_tx(cantp_sdu_id_t sdu, cantp_cancel_cause_t cause);
/**
 * @brief 终结 RX 事务并停止新增；返回 OK 不代表下层清退。
 * @param[in] sdu 实际配置的 RX 编号。
 * @param[in] cause EXTERNAL、DISABLED 或 SHUTDOWN。
 * @retval CANTP_RET_OK 已通知唯一取消终态，屏障须查询状态。
 * @retval CANTP_RET_NOT_INIT 未初始化。
 * @retval CANTP_RET_PARAM 编号、方向或原因非法。
 * @retval CANTP_RET_NO_DATA 没有活动事务，包括重复取消。
 */
cantp_ret_t cantp_cancel_rx(cantp_sdu_id_t sdu, cantp_cancel_cause_t cause);
/**
 * @brief 查询快照；失败保持输出原值。
 * @param[in] sdu 实际配置的编号。
 * @param[in] direction RX 或 TX，必须匹配该行配置。
 * @param[out] status 非空快照对象。
 * @retval CANTP_RET_OK 已写入快照。
 * @retval CANTP_RET_NOT_INIT 未初始化。
 * @retval CANTP_RET_PARAM 编号、方向或输出指针无效。
 */
cantp_ret_t cantp_get_status(cantp_sdu_id_t sdu, cantp_direction_t direction,
                             cantp_channel_status_t *status);
/**
 * @brief 发起停机取消；存在旧占用则保持初始化，等待调用方再次关闭。
 * @retval CANTP_RET_OK 全部下层清退，模块已关闭。
 * @retval CANTP_RET_NOT_INIT 未初始化。
 * @retval CANTP_RET_BUSY 已停止新增，仍有下层占用；不得重初始化。
 * @warning 返回 BUSY 时模块处于**半停机**（不受理新事务、但仍消费确认）。调用方
 *          **必须**重试本函数直到 `CANTP_RET_OK`，否则会停在既不工作也没关掉的状态。
 */
cantp_ret_t cantp_shutdown(void);
/**
 * @brief 有界推进全部实例；未初始化时安全返回。
 * @note 按 t_ms 调用；不阻塞。无返回值。
 */
void cantp_main(void);
/**
 * @brief 消费接收事实；成功发布前重读真实丢帧世代。
 * @param[in] event 非空借用帧；非法实例、空数据或非法长度安全丢弃。
 * @note 不保留指针；不合时宜帧只记录事件，无返回值。
 */
void cantp_rx_npdu(const cantp_rx_event_t *event);
/**
 * @brief 以实例、编号与 token 匹配下层终态；迟到终态只清旧占用。
 * @param[in] event 非空借用确认；非法或不匹配事件安全忽略。
 * @note 消费成功、失败和取消三类；无返回值。
 */
void cantp_tx_confirm(const cantp_confirm_event_t *event);
/**
 * @brief 记录真实丢帧世代，终结受影响的活动 RX。
 * @param[in] instance 实际实例下标，非法或未初始化时安全忽略。
 * @param[in] loss_epoch 真实丢帧世代，不因读取清零。
 * @note 无返回值。
 */
void cantp_lower_rx_loss(cantp_instance_id_t instance, uint32_t loss_epoch);
/**
 * @brief 每次真实下层服务记录时刻与 H 间隔峰值。
 * @param[in] instance 实际实例下标，非法或未初始化时安全忽略。
 * @param[in] observed_at_ms 与 now_ms 同域，允许回绕。
 * @note O(1)、无循环、无锁、无回调；允许常数分支；无返回值。
 */
void cantp_lower_serviced(cantp_instance_id_t instance, uint32_t observed_at_ms);

#endif
