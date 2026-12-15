/**
 * @file hal_can.h
 * @brief CAN 单实例由一个任务串行管理。ISR 入队，poll 分发，队满丢新。并发和邮箱限制见 can/readme.md。
 * @author  binbina
 * @version V1.7.1
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | 1.2.0 | 2026-09-28 | binbina | 拆分插件/契约：寄存器快照下沉 MCU 侧，vtable 摘除 get_regs |
 * | 1.3.0 | 2026-10-27 | binbina | 按《hal_can 专项评审》修 CAN-01~08 的**契约面**：init/start/stop 增加超时与“硬件已停”语义；send 明确按 `id_type` 校验并新增 BUS_OFF 拒绝；diag 新增 `rx_drop_nocb_count`/`tx_cancel_count` 并改为“逐字段一致”快照；确认回调增加 `token`；RX 队列文档由“丢旧保新”订正为“丢新+计数”；补并发契约与 poll 预算 |
 * | 1.3.1 | 2026-10-27 | binbina | CAN-05：初始化改有界SDK入口，明确超时硬件状态未知、DWT计时及同步操作合同。 |
 * | V1.6.0 | 2026-10-29 | binbina | 公开**每实例邮箱容量** `HAL_CAN0/1/2_RX_MB_CAP` 与 `HAL_CAN_TX_MB_CAP`（原本是三个驱动里的私有 `CAN_RX_MB_LIMIT`）。理由：RX 上限由共享消息 RAM 划分数决定（34/14/14），配置表填超了只会在**上电**被 `hal_can_init` 拒绝；公开后 cfg 能编译期断言、`cfgcheck` R28 能核对"头文件值 == 驱动值"防两处漂移 |
 * | V1.5.0 | 2026-10-28 | binbina | 补记 cad630c 的变更（当时漏记，评审指出）：新增 `hal_can_t::start_gen` 与只读查询 `hal_can_get_start_gen()` —— HAL 只提供"停过几次机"的事实，世代仍由上层编码进令牌；同时把 @version 与表内最新的 1.4.0 对齐（此前停在 1.3.1） |
 * | 1.4.0 | 2026-10-27 | binbina | T01/T02/T03：新增 `hal_can_send_tracked()`（令牌由上层给、确认原样回传，`HAL_CAN_TOKEN_NONE` 保留给未跟踪发送）；RX 回调改收 `hal_can_rx_event_t`（控制器 + MB 号 + ISR 观测时刻）；确认回调由**注册接口**接管（弱符号与三份重复定义撤销），签名经函数指针类型在编译期校验 |
 * | V1.6.1 | 2026-12-15 | binbina | 将实例拆分背景、队列及邮箱配置经验移至 CAN 文档 |
 * | V1.7.0 | 2026-12-15 | binbina | 公开中断覆盖范围，分开统计未匹配、非法帧与队列溢出 |
 * @ingroup hal_can
 * | V1.7.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_CAN_H
#define HAL_CAN_H

#include "hal_types.h"
#include "hal_comm.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_can CAN 通道抽象层
 * @brief 统一对象 + vtable + inline 包装的 CAN 通道接口 @ingroup hal_comm @{
 */

/** @brief 帧最大数据长度(经典 CAN 为 8 字节) */
#define HAL_CAN_MAX_DLC        8U
/** @brief 接收队列容量（帧）。满时丢新并增加 rx_drop_count。 */
#define HAL_CAN_RX_QUEUE_LEN   32U
/** @brief 接收回调槽数: 允许多个消费者(dbc 解包 / shell 打印 / 应用) */
#define HAL_CAN_RX_CB_MAX      4U
/** @brief 标准帧 ID 最大值(11 位) */
#define HAL_CAN_ID_MAX_STD     0x7FFU
/** @brief 扩展帧 ID 最大值(29 位, 发送参数校验用) */
#define HAL_CAN_ID_MAX_EXT     0x1FFFFFFFU

/**
 * @brief 令牌保留值：表示"本次发送不跟踪"
 * @note 上层（CanIf）发号必须从 1 开始，不用 0 表示"第一个请求"。
 */
#define HAL_CAN_TOKEN_NONE     0U

/** @brief CAN 报文帧 */
typedef struct {
    uint32_t          id;        /**< 报文 ID(11 位或 29 位) */
    hal_can_id_type_t id_type;   /**< ID 类型: 标准帧/扩展帧（类型定义见 hal_types.h） */
    uint8_t           dlc;       /**< 数据长度(字节) */
    uint8_t           data[HAL_CAN_MAX_DLC]; /**< 数据载荷 */
} hal_can_frame_t;

/**
 * @brief 接收事件（ISR 观测 → 主循环分发）
 * @note 借用期：回调拿到的指针指向 `poll()` 的栈上临时量，只在本次回调返回前 有效。回调内可立即消费；需要跨周期保存必须自行复制，不得存指针。
 * @note @ref rx_at_ms 精度为 1 ms（取自 `hal_systick_ms()`），同一毫秒内的多帧 共享同一时刻；它用于超时/抖动/诊断，不用于位级时序测量。
 */
typedef struct {
    uint32_t          rx_at_ms;   /**< ISR 观测时刻(ms，0 = 时基尚未启动) */
    uint8_t           controller; /**< 硬件控制器实例号（`hal_obj_t.instance`） */
    uint8_t           mb;         /**< 本实例内的 RX 邮箱号(0..rx_mb_num-1) */
    hal_can_frame_t   frame;      /**< 帧内容（ID/类型/DLC/数据） */
} hal_can_rx_event_t;

/**
 * @brief 接收回调
 * @param event 接收事件（控制器 + MB + 观测时刻 + 帧）
 */
typedef void (*hal_can_rx_callback_t)(const hal_can_rx_event_t *event);

/**
 * @brief 发送确认回调（由上层注册，HAL 只负责调用）
 * @param controller 控制器实例号
 * @param can_id 完成（或失败）的报文 ID
 * @param req_token 发送时由调用方给出的令牌：`hal_can_send_tracked()` 原样回传； `hal_can_send()` 恒为 @ref HAL_CAN_TOKEN_NONE
 * @param result @ref HAL_OK 已上总线且收到 ACK； @ref HAL_ERR_CAN_TX_FULL 超时未完成； @ref HAL_ERR_CAN_CANCELLED stop/deinit 时被取消（结果未知）
 * @note 每个已受理请求恰好回调一次（完成 / 超时 / 取消三者互斥）， 由 `poll()` 与 `stop/deinit` 在任务上下文触发，不会在 ISR 里重入。
 */
typedef void (*hal_can_tx_confirm_t)(uint8_t controller, uint32_t can_id,
                                     uint32_t req_token, hal_status_t result);

/**
 * @brief CAN 控制器错误状态
 * @details 对齐 AUTOSAR SWS CanDrv 的 `Can_GetControllerErrorState()` 三态， 枚举名直采 AUTOSAR 命名（自解释且与规范一致）。
 */
typedef enum {
    HAL_CAN_ERRORSTATE_ACTIVE  = 0, /**< 错误主动：TEC ≤ 127 且 REC ≤ 127（正常） */
    HAL_CAN_ERRORSTATE_PASSIVE = 1, /**< 错误被动：TEC > 127 或 REC > 127（已降级） */
    HAL_CAN_ERRORSTATE_BUSOFF  = 2, /**< 总线关闭：TEC > 255（已脱离总线） */
} hal_can_error_state_t;

/**
 * @brief 通道诊断统计信息
 * @note 计数没有多写者：`rx_drop_count` 只由 ISR 写；无消费者丢弃走 `rx_drop_nocb_count`（只由 poll 写）⇒ 不会因读改写竞争丢增量。
 */
typedef struct {
    uint32_t     rx_count;          /**< 成功入队接收帧数（ISR 写） */
    uint32_t     rx_drop_count;     /**< 队列满丢弃帧数（**只由 ISR 写**，丢新） */
    uint32_t     rx_unmatched_count; /**< 无匹配的逻辑邮箱（ISR 写） */
    uint32_t     rx_invalid_count;   /**< 远程帧、FD 或超长帧（ISR 写） */
    uint32_t     rx_drop_nocb_count;/**< 已出队但**无消费者**而丢弃的帧数（只由 poll 写） */
    uint32_t     tx_count;          /**< 发送受理帧数(SDK 请求已提交, 不代表上总线) */
    uint32_t     tx_done_count;     /**< 发送完成帧数(总线发出且收到 ACK, 官方语义) */
    uint32_t     tx_busy_count;     /**< 发送忙次数(所有 TX MB 均被占用) */
    uint32_t     tx_cancel_count;   /**< stop/deinit 时被取消的在途请求数（结果未知） */
    /**
     * @brief 发送超时次数(异步确认)
     * @note 与 tx_done_count 配对使用: done 增 = 真发出; timeout 增 = 发不出。
     */
    uint32_t     tx_timeout_count;
    uint32_t     busoff_count;      /**< 进入 bus-off 次数(错误 ISR 统计) */
    uint32_t     error_count;       /**< 错误事件次数 */
    uint32_t     last_error_event;  /**< 最近一次错误事件(1=发生过错误) */
    /** @brief 最近一次错误码(统一, 与 i2c/spi 对齐) */
    hal_status_t last_error;
} hal_can_diag_t;

/** @brief CAN 对象前向声明 */
typedef struct hal_can hal_can_t;

/**
 * @brief CAN 方法表（vtable，共享 const）
 * @details 所有实例共用一张方法表；新增方法只能追加在末尾，字段顺序冻结。 每个函数指针的首参均为对象自身 @p self。
 */
typedef struct hal_can_ops {
    /**
     * @brief 初始化硬件(MB 邮箱配置 + 位时序)
     * @param self 对象
     * @retval HAL_OK 成功（已复核配置，并确认控制器停止）
     * @retval HAL_ERR_PARAM 零波特率 / 位时序不可实现
     * @retval HAL_ERR_HARDWARE 时钟查询失败（不得把 0 时钟当成功）
     * @retval HAL_ERR_NOT_SUPPORTED FIFO 接收请求 / 滤波或 TX 数量超容量
     * @retval HAL_ERR_TIMEOUT 硬件握手超时，实例不可用，硬件状态未知
     * @note 不清除接收回调订阅；订阅只由 deinit 解除。
     * @retval HAL_ERR_NOT_READY 无法建立可靠的计时预算
     * @note init/start/stop 保留同步完成语义，使用DWT自由运行计数；调用期间不得切换内核时钟。
     * @warning 计数器停滞时使用有限轮询兜底，此时不承诺2ms时间上界。
     */
    hal_status_t (*init)(hal_can_t *self);
    /** @brief 反初始化: 了结在途请求 + 停硬件 + 关中断 + 解除回调订阅 */
    hal_status_t (*deinit)(hal_can_t *self);
    /**
     * @brief 启动控制器, 撤销冻结并开中断（有界，超时返回 HAL_ERR_TIMEOUT）
     * @retval HAL_OK / @ref HAL_ERR_NOT_INIT / @ref HAL_ERR_TIMEOUT
     */
    hal_status_t (*start)(hal_can_t *self);
    /**
     * @brief 停止控制器: 拒绝新发 → 了结在途 → 真正停住硬件 → 关中断
     * @retval HAL_OK 已确认停住
     * @retval @ref HAL_ERR_TIMEOUT 硬件未按时进入低功耗（状态未知，应复位）
     * @retval @ref HAL_ERR_NOT_INIT
     */
    hal_status_t (*stop)(hal_can_t *self);
    /**
     * @brief 异步发送一帧：只投递到硬件邮箱即返回, 不等待发送完成
     * @param frame 待发送帧, 不得为 NULL
     * @retval HAL_OK 已受理(不代表已上总线)
     * @retval @ref HAL_ERR_CAN_TX_FULL TX 邮箱全忙
     * @retval @ref HAL_ERR_CAN_BUS_OFF 控制器处于 bus-off
     * @retval @ref HAL_ERR_PARAM 帧类型非法 / 标准帧 ID 超 11 位 / DLC 超限
     * @retval @ref HAL_ERR_NOT_READY 未 start
     * @note 帧类型由 `frame->id_type` 决定，不得用 ID 数值推断 IDE。
     * @note 语义对齐 AUTOSAR `Can_Write`；发送结果见 @ref hal_can_diag_t
     */
    hal_status_t (*send)(hal_can_t *self, const hal_can_frame_t *frame);
    /** @brief 主循环调用: 出队接收帧并分发回调（单次最多 8 帧） */
    void (*poll)(hal_can_t *self);
    /** @brief 注册接收回调(多槽, 重复/槽满忽略) */
    void (*set_rx_callback)(hal_can_t *self, hal_can_rx_callback_t callback);
    /** @brief 读取诊断统计 */
    void (*get_diag)(hal_can_t *self, hal_can_diag_t *diag);

    /**
     * @brief 读取控制器错误状态(ACTIVE/PASSIVE/BUSOFF; vtable 末尾追加)
     * @note 健康判据应查本状态而非 busoff 计数器(后者可能因中断被屏蔽而恒 0)
     */
    hal_can_error_state_t (*get_error_state)(hal_can_t *self);
    /**
     * @brief 带令牌发送（vtable 末尾追加；令牌由上层给，确认原样回传）
     * @param self 对象
     * @param frame 待发送帧, 不得为 NULL
     * @param req_token 请求标识, 不得为 @ref HAL_CAN_TOKEN_NONE；同一控制器上 两个在途请求不得使用相同令牌
     * @retval HAL_OK 已受理(不代表已上总线)
     * @retval @ref HAL_ERR_PARAM 帧非法 / 令牌为 0 / 令牌与在途请求重复
     * @retval 其余同 @ref hal_can_ops_t::send
     * @note 失败返回（含 TX_FULL/BUS_OFF/NOT_READY）不会产生该令牌的确认； 只有 `HAL_OK` 的请求才会在之后收到恰好一次确认。
     * @note HAL 不解释令牌，也不发号、不做世代管理：世代由上层编码进令牌。
     */
    hal_status_t (*send_tracked)(hal_can_t *self, const hal_can_frame_t *frame,
                                 uint32_t req_token);

    /**
     * @brief 设置 listen-only 模式（只收不发、不对收到的帧产生 ACK；vtable 末尾追加）
     * @details 控制器要求 `CTRL1[LOM]` 只能在冻结态写，本方法内部完成 进冻结 → 写位 → 解冻的往返，两步都走有界等待。
     * @param [in] self 实例对象
     * @param [in] enable 真为只收不发；假为恢复正常收发
     * @retval HAL_OK 已写入并回读复核
     * @retval @ref HAL_ERR_NOT_INIT 该通道未初始化
     * @retval @ref HAL_ERR_TIMEOUT 冻结或解冻未在 @ref HAL_CAN_MODE_TIMEOUT_MS 内确认
     * @note 与 start/stop 正交：本方法只改模式位，不改变控制器的运行/停止。 设成 listen-only 后控制器仍未监听总线，调用方必须再 `start`。
     * @note 恢复 `enable=false` 后同样需要 `start` 才会重新参与仲裁与应答。
     */
    hal_status_t (*set_listen_only)(hal_can_t *self, bool enable);
} hal_can_ops_t;

/**
 * @brief CAN 对象
 * @details 首两成员顺序冻结（@ref hal_obj_t + ops 指针），后续字段只追加不改序。
 * @warning 私有字段(initialized/started/tx_round/diag)禁止外部直接读写， 统一通过 inline 包装或 get_diag 访问。
 */
struct hal_can {
    hal_obj_t            obj;          /**< 基类(name + instance)，首成员冻结 */
    const hal_can_ops_t *ops;          /**< 方法表 vtable，次成员冻结 */

    uint8_t              initialized;  /**< 硬件已初始化标志 */
    uint8_t              started;      /**< 控制器已启动标志 */
    uint8_t              tx_round;     /**< TX MB 轮换游标(N 缓冲, 发送时 % 邮箱数取模) */
    hal_can_diag_t       diag;         /**< 通道诊断统计 */
    const hal_can_mb_cfg_t *mb_cfg;    /**< MB/FIFO 配置(框架层从 cfg 注入, init 时读取) */
    /**
     * @brief 启动世代：每次 `start` 成功后 +1（复位不归零）
     * @note 32 位回绕对本项目不可达（约 42 亿次启停）。
     */
    uint32_t             start_gen;
};

/* 实例名与板级丝印对齐(`cfg_can.c` 的通道名); **网络归属由 canif 层决定** */
/** @brief CAN0 实例(FlexCAN0, 板级丝印 `CAN通信1`) */
extern hal_can_t hal_can0;
/** @brief CAN1 实例(FlexCAN1, 板级丝印 `CAN通信2`) */
extern hal_can_t hal_can1;
/** @brief CAN2 实例(FlexCAN2, 板级丝印 `CAN通信3`) */
extern hal_can_t hal_can2;
/* 本板未引出 FlexCAN3。 */

#define HAL_CAN_MB_IRQ_COVER (16U)   /**< 当前仅启用 MB0 至 MB15 的中断 */
#define HAL_CAN0_RX_MB_CAP   (34U)   /**< CAN0 RX 邮箱上限（RAM 划分数决定） */
#define HAL_CAN1_RX_MB_CAP   (14U)   /**< CAN1 RX 邮箱上限 */
#define HAL_CAN2_RX_MB_CAP   (14U)   /**< CAN2 RX 邮箱上限 */
#define HAL_CAN_TX_MB_CAP    (4U)    /**< TX 邮箱上限（三实例一致） */

/** @brief 初始化硬件 */
static inline hal_status_t hal_can_init(hal_can_t *self)
{
    return self->ops->init(self);
}

/** @brief 反初始化 */
static inline hal_status_t hal_can_deinit(hal_can_t *self)
{
    return self->ops->deinit(self);
}

/** @brief 启动控制器 */
static inline hal_status_t hal_can_start(hal_can_t *self)
{
    return self->ops->start(self);
}

/** @brief 停止控制器 */
static inline hal_status_t hal_can_stop(hal_can_t *self)
{
    return self->ops->stop(self);
}

/**
 * @brief 发送一帧（异步：只投递，不等待发送完成）
 * @param [in] self CAN 实例对象，不得为 NULL
 * @param [in] frame 待发帧，不得为 NULL
 * @return 执行结果
 * @retval HAL_OK 已受理（不代表已上总线）
 * @retval HAL_ERR_CAN_TX_FULL TX 邮箱全忙，本次未受理（调用方可下轮重试）
 * @retval HAL_ERR_CAN_BUS_OFF 控制器处于 bus-off，不可发送
 * @retval HAL_ERR_PARAM frame 为 NULL 或字段非法
 * @retval HAL_ERR_NOT_READY 控制器未启动
 */
static inline hal_status_t hal_can_send(hal_can_t *self,
                                        const hal_can_frame_t *frame)
{
    return self->ops->send(self, frame);
}

/**
 * @brief 带令牌发送一帧（异步，确认原样回传该令牌）
 * @param [in] self CAN 实例对象，不得为 NULL
 * @param [in] frame 待发帧，不得为 NULL
 * @param [in] req_token 请求标识，不得为 0（0 保留给 @ref hal_can_send）
 * @return 执行结果（同 @ref hal_can_send）
 * @retval HAL_ERR_PARAM 令牌为 0，或与同一控制器上的在途请求重复
 * @warning 确认回调需先经 @ref hal_can_set_tx_confirm 注册；未注册时确认被丢弃 （诊断计数仍会更新），本层不缓存、不重放。
 */
static inline hal_status_t hal_can_send_tracked(hal_can_t *self,
                                                const hal_can_frame_t *frame,
                                                uint32_t req_token)
{
    return self->ops->send_tracked(self, frame, req_token);
}

/** @brief 主循环分发接收帧 */
static inline void hal_can_poll(hal_can_t *self)
{
    self->ops->poll(self);
}

/** @brief 注册接收回调 */
static inline void hal_can_set_rx_callback(hal_can_t *self,
                                           hal_can_rx_callback_t callback)
{
    self->ops->set_rx_callback(self, callback);
}

/** @brief 读取诊断统计 */
static inline void hal_can_get_diag(hal_can_t *self, hal_can_diag_t *diag)
{
    self->ops->get_diag(self, diag);
}

/**
 * @brief 通道硬件是否已初始化(@ref hal_can_init 成功)
 * @note healthy-check 用途：应用层判断"该通道能否取样诊断统计"，避免 在未 init 的实例上解引用 ops（@ref hal_can_get_diag 不做空指针防护）
 */
static inline bool hal_can_is_initialized(hal_can_t *self)
{
    return (self != NULL) && (self->initialized != 0U);
}

/**
 * @brief 通道控制器是否处于启动(run)态(@ref hal_can_start 成功)
 * @note 试运行健康判据之一：CAN 未启动 = 关键通信不可用，不应确认新 bank
 */
/**
 * @brief 读取控制器启动世代（每次 start 成功后 +1）
 * @param [in] self 实例（可为 NULL，返回 0）
 * @return 世代号；0 表示从未启动过
 * @note 用途见 @c hal_can_t::start_gen：上层据此丢弃"跨停机"的陈旧请求。
 */
static inline uint32_t hal_can_get_start_gen(hal_can_t *self)
{
    return (self != NULL) ? self->start_gen : 0U;
}

static inline bool hal_can_is_started(hal_can_t *self)
{
    return (self != NULL) && (self->started != 0U);
}

/**
 * @brief 读取控制器错误状态
 * @param [in] self CAN 实例对象，不得为 NULL
 * @return 错误状态 @ref hal_can_error_state_t
 * @note 语义对齐 AUTOSAR `Can_GetControllerErrorState()`。
 */
static inline hal_can_error_state_t hal_can_get_error_state(hal_can_t *self)
{
    return self->ops->get_error_state(self);
}

/**
 * @brief 设置 listen-only 模式（只收不发）
 * @param [in] self CAN 实例对象，不得为 NULL
 * @param [in] enable 真为只收不发；假为恢复正常收发
 * @return 同 @ref hal_can_ops_t::set_listen_only
 * @note 不会自动启动/停止控制器；设置后仍需 @ref hal_can_start。
 * @note listen-only 用于"只听不干扰"的观测场景（如诊断监听、总线分析）。 处于该模式时控制器不发 ACK，若总线上只有本节点，对端会持续重试。
 */
static inline hal_status_t hal_can_set_listen_only(hal_can_t *self, bool enable)
{
    return self->ops->set_listen_only(self, enable);
}

/**
 * @brief 注册发送确认回调（全局唯一，覆盖所有控制器实例）
 * @param [in] callback 确认回调，不得为 NULL
 * @return 注册结果
 * @retval HAL_OK 注册成功，或与已注册的同一回调重复注册（幂等）
 * @retval HAL_ERR_PARAM @p callback 为 NULL（本接口不支持注销）
 * @retval HAL_ERR_BUSY 已有另一个回调注册（拒绝静默替换，防止双确认）
 * @note 确认已带 @ref controller，一个回调即可分发到多个网络，不必按实例注册。
 */
hal_status_t hal_can_set_tx_confirm(hal_can_tx_confirm_t callback);

hal_status_t hal_can_start_all(void);
hal_status_t hal_can_stop_all(void);

/**
 * @brief 复位所有已初始化的 CAN 外设（寄存器回复位默认值，同时关中断）
 * @retval HAL_OK 全部成功
 * @retval HAL_ERR_HARDWARE 至少一个模块复位失败
 * @warning 不复位片外收发器（属 trcv 职责）；不复位引脚复用配置。
 */
hal_status_t hal_can_soft_reset_all(void);

hal_status_t hal_can_soft_reset_ch(uint8_t idx);
hal_status_t hal_can_start_ch(uint8_t idx);
hal_status_t hal_can_stop_ch(uint8_t idx);
/**
 * @brief 设置通道的 listen-only 模式（只收不发）。
 * @param [in] idx 通道下标（0 ~ CFG_CAN_COUNT-1）
 * @param [in] enable 真为只收不发；假为恢复正常收发
 * @return 同 @ref hal_can_ops_t::set_listen_only
 * @note 只改模式位，不改变运行/停止；设置后仍需 @ref hal_can_start_ch。
 */
hal_status_t hal_can_set_listen_only_ch(uint8_t idx, bool enable);
void         hal_can_poll_all(void);
hal_status_t hal_can_send_ch(uint8_t idx, const hal_can_frame_t *frame);
hal_can_t   *hal_can_get_ch(uint8_t idx);
const char  *hal_can_get_ch_name(uint8_t idx);
uint8_t      hal_can_get_ch_count(void);
const hal_can_mb_cfg_t *hal_can_get_ch_mb(uint8_t idx);

/**
 * @}
 */ /* end of defgroup hal_can */

#ifdef __cplusplus
}
#endif

#endif /* HAL_CAN_H */
