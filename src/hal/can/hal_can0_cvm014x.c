/**
 * @file hal_can0_cvm014x.c
 * @brief CAN 单实例由一个任务串行管理。ISR 入队，poll 分发，队满丢新。并发和邮箱限制见 can/readme.md。
 * @author  binbina
 * @version V3.5.1
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | 3.0.1 | 2026-10-26 | binbina | 修 H02：接收队列满时由"丢最旧"(ISR 改 r_ptr, 破坏 lwrb SPSC)改为"丢新 + 计数"；修 H03：TX 邮箱占用改由独立 `tx_pending[]` 表达，不再用 `tx_wait == 0` 判空闲（时间戳 0 是合法值，会导致刚发出的帧被覆盖、完成轮询被跳过） |
 * | 3.1.0 | 2026-10-27 | binbina | 按《hal_can 专项评审 2026-10-27》修 CAN-01~08：①stop/deinit 真正停硬件并了结在途请求；②发送按 `id_type` 校验并决定 IDE；③TX 槽位改 FREE/RESERVED/IN_FLIGHT 三态，轮询只监督 IN_FLIGHT；④初始化拒绝无效时钟/零波特率/不可实现位时序，并复核配置落位；⑤start/stop 改有界模式转换(超时返回 TIMEOUT)；⑥diag 去多写者、快照语义改为逐字段一致；⑦Bus-Off 错误码不再被通用错误覆盖；⑧poll 增加单次处理预算。另：配置超容量改为显式拒绝、init 不再清空回调订阅、发送确认增加 token。 |
 * | 3.1.1 | 2026-10-27 | binbina | CAN-05：SDK六处等待共用DWT截止时间、显式失败传播；init完成后确认硬件停止，start共用转换预算。 |
 * | 3.2.0 | 2026-10-27 | binbina | T01/T02/T03：①新增 `can_send_tracked()`，令牌由上层发号、确认原样回传，`send()` 走同一实现并回传 `HAL_CAN_TOKEN_NONE`，在途同令牌按 PARAM 拒绝；②RX 队列元素由裸帧改为 `hal_can_rx_event_t`（控制器 + MB + ISR 观测时刻），ISR 先取时刻再搬数据，push/pop 拆为可主机验证的纯函数；③确认改调 `hal_can_dispatch_tx_confirm()`，撤销本文件的 `CanIf_TxConfirmation` 前置声明与 `__weak` 空实现 |
 * | V3.3.0 | 2026-10-28 | binbina | 补记 2026-10-27 cad630c 的变更（当时漏记，评审指出）：①`can_start()` 成功后 `start_gen` +1，失败路径不递增（否则"没起来"也会让上层把在队请求判成陈旧，等于静默丢命令）；②RXIMR 结论由"芯片没有该寄存器"改为"实测不生效、根因未定"，列出未排除项 —— 仅注释，行为不变 |
 * | V3.4.0 | 2026-11-02 | binbina | 修 RX 邮箱号上报（上板实测）：本平台 RXIMR 不生效，帧落在**编号最低的空闲邮箱**而非设计邮箱；直接上报物理号会让 CanIf 按 (controller,mb) 绑定的 HRH 全部查不到（`no_hrh` 持续增长、`cantp rx` 恒 0、诊断零响应）。改为按配置滤波表软件匹配，上报**逻辑**邮箱号（表项索引）；换到 RXIMR 生效的型号时是恒等映射 |
 * | V3.4.1 | 2026-12-15 | binbina | 将实例拆分背景、队列及邮箱配置经验移至 CAN 文档 |
 * | V3.5.0 | 2026-12-15 | binbina | 修正物理邮箱 CS 地址，保留真实 IDE，拒绝错型、远程、FD 和超长帧 |
 * | V3.5.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <string.h>

#include "hal_can.h"
#include "hal_can_rx_match.h"
#include "hal_can_rx_cvm014x.h"
#include "hal_can_priv.h"   /* 内部接缝：确认回调的唯一存放点/分发点（不进 include/） */
#include "hal_clock.h"
#include "hal_irq.h"
#include "hal_systick.h"    /* 异步 TX 确认超时 + bus-off L1/L2 退避判时 */
#include "lwrb.h"
#include "drivers/flexcan/flexcan_drv.h"
#include "drivers/cpu/cva/CVM014x.h"
#include "hal_can_cvm014x_dbg.h"

#define CAN_REG          (CAN0)       /**< FlexCAN 寄存器基址 token（SDK 定义） */
#define CAN_RAM_NUM      (3U)       /**< 共享消息 RAM 划分（官方 `mcu.c` 事实；本组按实例递减） */
#define CAN_RX_MB_LIMIT  (34U)     /**< RX 邮箱容量上限（由 RAM 划分数决定，**不可统一取大**） */
#define CAN_NAME         "CAN0_BODY"      /**< 诊断显示名（板级网络名由 `cfg_can.c` 的通道表另给） */
#define CAN_MB_IRQ       ((uint16_t)CAN0_ORed_0_15_MB_IRQn) /**< MB0~15 合并中断（本组统一只挂这一条） */
#define CAN_BUS_IRQ      ((uint16_t)CAN0_ORed_IRQn)         /**< bus-off / Tx·Rx Warning */
#define CAN_ERR_IRQ      ((uint16_t)CAN0_Error_IRQn)        /**< 总线错误(bit/stuff/crc/form/ack/ovr) */

/* 公共常量 */

/** @brief TX 完成异步确认超时(ms) */
#define HAL_CAN_TX_CONFIRM_TIMEOUT_MS   (20U)

/**
 * @brief 控制器模式转换（进/出低功耗、撤销冻结）的有界等待上限(ms)
 * @note 2ms为项目初始配置，需按目标板测量确认；不是AUTOSAR规定值。
 */
#define HAL_CAN_MODE_TIMEOUT_MS         (2U)

/**
 * @brief 有界等待的兜底自旋上限（防止DWT计数器异常停止推进）
 * @details 正常路径由DWT时间差退出；本上限只在计数器停滞时兜底，避免"超时判断本身失效"又变成新的无界等待。
 */
#define HAL_CAN_MODE_SPIN_LIMIT         (200000UL)

/** @brief poll 单次最多分发的接收帧数 */
#define HAL_CAN_RX_POLL_BUDGET          (8U)

#define CAN_TX_SLOT_FREE      (0U)  /**< 空闲：可被下一次发送占用 */
#define CAN_TX_SLOT_RESERVED  (1U)  /**< 已选槽并写软件元数据，硬件尚未提交完成 */
#define CAN_TX_SLOT_INFLIGHT  (2U)  /**< 硬件请求已提交，等待完成标志或超时 */

/** @brief RX 邮箱容量（按全组最大值取；非 0 号实例由 `CAN_RX_MB_LIMIT` 收窄） */
#define HAL_CAN_RX_MB_MAX       (34U)
/** @brief TX 邮箱容量（异步确认状态数组维度） */
#define HAL_CAN_TX_MB_MAX       (4U)
/** @brief MB 配置表容量（RX 上限 + TX 上限） */
#define HAL_CAN_MB_TOTAL_MAX    (HAL_CAN_RX_MB_MAX + HAL_CAN_TX_MB_MAX)

/**
 * @brief 单条 MB 中断线（`0_15`）能覆盖的邮箱数
 * @details 统一只使能这一条线；实际用到的 MB 数超限时 `can_init` 显式拒绝。
 * @see can/readme.md
 */

/* 每实例私有状态 */

/** @brief 单个 CAN 实例的平台私有状态 */
typedef struct {
    FlexCanDrvType        drv;          /**< FlexCan 驱动对象（绑定本实例寄存器） */
    lwrb_t                rx_rb;        /**< 接收软件队列（SPSC，见下；元素是**事件**不是裸帧） */
    /**
     * @brief 接收队列存储区
     * @note `+1U` 是 lwrb 的保留字节：环用 `r == w` 表示空，故可用容量=size-1。 元素变大后单实例存储由 32×21 增至 32×28 字节（+224 B/实例）。
     */
    uint8_t               rx_storage[(HAL_CAN_RX_QUEUE_LEN + 1U) * sizeof(hal_can_rx_event_t)];
    hal_can_rx_callback_t rx_cb[HAL_CAN_RX_CB_MAX];     /**< 接收回调槽 */
    uint8_t               rx_is_ext[HAL_CAN_RX_MB_MAX]; /**< 每 RX MB 的帧类型(1=扩展) */
    /** @brief 原始 RX 滤波表（供 hal_can_rx_match_mb 做逻辑邮箱号匹配） */
    const hal_can_mb_filter_t *rx_filter;
    uint8_t               rx_mb_num;    /**< RX 邮箱总数(= 滤波表项数) */
    uint8_t               tx_mb_num;    /**< TX 邮箱数(1~HAL_CAN_TX_MB_MAX) */
    uint8_t               tx_mb0;       /**< 第 1 个 TX 邮箱号 = rx_mb_num */
    uint8_t               tx_mb1;       /**< 第 2 个 TX 邮箱号 = tx_mb0+1 */
    uint8_t               tx_timed_out[HAL_CAN_TX_MB_MAX];  /**< 是否已计入超时 */
    /** @brief 邮箱状态 */
    uint8_t               tx_state[HAL_CAN_TX_MB_MAX];
    uint32_t              tx_wait[HAL_CAN_TX_MB_MAX];       /**< 挂起起始时刻(ms)，仅 INFLIGHT 时有意义 */
    uint32_t              tx_id[HAL_CAN_TX_MB_MAX];         /**< 挂起帧 ID(确认时回传 CanIf) */
    /** @brief 每次发送的请求令牌 */
    uint32_t              tx_token[HAL_CAN_TX_MB_MAX];
    hal_can_cvm014x_snap_t snap;
    uint32_t               err_status;      /**< 最近一次错误状态字(**硬件位图**)，同上 */
    /** @brief bus-off 粘滞标志 */
    uint8_t                busoff_latched;
} hal_can_ctx_t;

/** @brief 本实例的私有状态 */
static hal_can_ctx_t s_ctx;

/* 前置声明：`can_deinit` 需要调用 `can_stop`（定义在本文件后部）； */
static hal_status_t can_stop(hal_can_t *self);

/**
 * @brief MB 配置表暂存（三实例共用）
 * @warning 不可重入：`can_init` 之间不得并发。当前调用点全部在启动序列中串行执行。
 */
static FlexCanDrv_MsgCfgType s_mb_cfg_scratch[HAL_CAN_MB_TOTAL_MAX];

/** @brief 默认 RX 滤波表（cfg 未注入时兜底用） */
static const hal_can_mb_filter_t s_default_filter[8U] = {
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
    { .id = 0U, .mask = 0x00000000U, .id_type = HAL_CAN_ID_STD },
};
/** @brief 默认 MB 配置（8 标准帧 RX 全收 + 2 TX 双缓冲 + 500 kbps） */
static const hal_can_mb_cfg_t s_default_mb = {
    .rx_filter     = s_default_filter,
    .rx_filter_num = 8U,
    .fifo_enable   = false,
    .tx_mb_num     = 2U,
    .baudrate      = 500000U,
};

/* 可复用辅助 */

/**
 * @brief 抓取关键寄存器快照存入 diag(引擎死因判据)
 * @param [in] self 实例对象
 */
static void can_snap_regs(void)
{
    FlexCanRegType *reg = s_ctx.drv.flexCanReg;

    s_ctx.snap.mcr    = reg->MCR;
    s_ctx.snap.ctrl1  = reg->CTRL1;
    s_ctx.snap.ecr    = reg->ECR;
    s_ctx.snap.esr1   = reg->ESR1;
    s_ctx.snap.iflag1 = reg->IFLAG1;
    s_ctx.snap.valid  = 1U;
}

/**
 * @brief 查询 CAN 工作时钟 = APB 总线时钟
 * @return APB 频率(Hz); 查询失败返回 0
 */
static uint32_t can_bus_clock(void)
{
    uint32_t freq = 0U;

    if (hal_clock_get_freq(HAL_CLOCK_APB, &freq) != HAL_OK) {
        return 0U;
    }
    return freq;
}

/**
 * @brief 接收事件入队（生产者侧：只由 RX 中断调用）
 * @param [in,out] rb 接收队列
 * @param [in] ev 待入队事件（控制器/MB/观测时刻/帧 已绑定）
 * @return true = 已整帧入队；false = 空间不足，本事件整条丢弃
 */
static bool can_rx_event_push(lwrb_t *rb, const hal_can_rx_event_t *ev)
{
    if (lwrb_get_free(rb) < (lwrb_sz_t)sizeof(*ev)) {
        return false;
    }
    return lwrb_write(rb, ev, (lwrb_sz_t)sizeof(*ev)) == (lwrb_sz_t)sizeof(*ev);
}

/**
 * @brief 接收事件出队（消费者侧：只由 `can_poll()` 调用）
 * @param [in,out] rb 接收队列
 * @param [out] out 取出的完整事件（`false` 时内容未定义）
 * @return true = 取到一条完整事件；false = 队列空
 * @note 返回值必须按 `sizeof(*out)` 整条比对：`lwrb_read` 允许部分读， 忽略返回值会把半条事件当完整事件分发给上层。
 * @note 出队即出环 —— 上层若要保留（例如慢速打印），负责自行复制。
 */
static bool can_rx_event_pop(lwrb_t *rb, hal_can_rx_event_t *out)
{
    return lwrb_read(rb, out, (lwrb_sz_t)sizeof(*out)) == (lwrb_sz_t)sizeof(*out);
}

/**
 * @brief 在 TX 邮箱表里挑一个空闲(FREE)槽位（纯逻辑，不碰硬件）
 * @param [in] state 每槽位状态数组（@ref CAN_TX_SLOT_FREE 等）
 * @param [in] mb_num 槽位总数
 * @param [in,out] round 轮转起点；返回时更新为"下一个起点"
 * @return 槽位下标（0 ~ mb_num-1）；@c 0xFF 表示无空闲槽位
 * @note 本函数是纯函数（只读 state、只写 round），故可被主机级用例 直接抽取验证（`scripts/tests/test_hal_can_review.py`）。
 */
static uint8_t can_tx_slot_alloc(const uint8_t *state, uint8_t mb_num,
                                 uint8_t *round)
{
    uint8_t k;

    for (k = 0U; k < mb_num; k++) {
        uint8_t idx = (uint8_t)(((*round) + k) % mb_num);

        if (state[idx] == CAN_TX_SLOT_FREE) {
            *round = (uint8_t)((idx + 1U) % mb_num);
            return idx;
        }
    }
    return 0xFFU;
}

/**
 * @brief 发送前的帧参数校验
 * @param [in] frame 待发帧；NULL 视为非法
 * @return true = 参数合法，可以继续；false = 应返回 @ref HAL_ERR_PARAM
 * @note 校验顺序固定：①空指针 ②DLC 上限 ③帧类型枚举 ④按类型检查 ID 上限 （标准帧查 11 位、扩展帧查 29 位）。全部检查通过后才允许占邮箱。
 */
static bool can_frame_check(const hal_can_frame_t *frame)
{
    if (frame == NULL) {
        return false;
    }
    if (frame->dlc > HAL_CAN_MAX_DLC) {
        return false;
    }
    if ((frame->id_type != HAL_CAN_ID_STD) && (frame->id_type != HAL_CAN_ID_EXT)) {
        return false;
    }
    if (frame->id_type == HAL_CAN_ID_STD) {
        return (frame->id <= HAL_CAN_ID_MAX_STD);
    }
    return (frame->id <= HAL_CAN_ID_MAX_EXT);
}

/**
 * @brief 控制器当前是否处于 bus-off（读 `ESR1[FLTCONF]`，不依赖软件计数）
 * @return true = bus-off（不可发送）；false = Active/Passive 或寄存器未绑定
 */
static bool can_is_busoff(void)
{
    FlexCanRegType *reg = s_ctx.drv.flexCanReg;
    uint32_t        flt;

    if (reg == NULL) {
        return true;    /* 未绑定寄存器 = 不可发送，按最保守处理 */
    }
    flt = (reg->ESR1 & FLEXCAN_ESR1_FLTCONF_MASK) >> FLEXCAN_ESR1_FLTCONF_SHIFT;
    return (flt == 2U);
}

/**
 * @brief 把一个 TX 邮箱交还软件（清挂起的 TX_REQUEST + 清完成标志）
 * @param [in] drv 本实例驱动对象
 * @param [in] mb 目标邮箱号
 */
static void can_tx_mb_release(FlexCanDrvType *drv, uint8_t mb)
{
    FlexCanDrv_MsgCfgType c;

    (void)memset(&c, 0, sizeof(c));
    c.msgBufId       = mb;
    c.msgBufLen      = 1U;      /* 单邮箱: 深度 1 */
    c.msgId          = 0U;      /* TX 帧 ID 发送前由 can_send 刷新 */
    c.isExtMsgId     = false;
    c.intEnable      = false;   /* TX 走 GetMsgObjFlag 轮询, 不用中断 */
    c.msgType        = FLEXCANDRV_MSGTYPE_TX;
    c.dlc            = DLC_BYTE_8;
    c.individualMask = 0U;

    (void)FlexCanDrv_CfgMsgObj(drv, &c, mb);
    FlexCanDrv_ClearMsgObjFlag(drv, mb);
}

/** @brief 一次同步操作共用的截止时间；DWT 不清零，时钟须保持不变。 */
typedef struct {
    uint32_t start_cycles;
    uint32_t limit_cycles;
    uint32_t polls;
} can_deadline_t;

/* 初始化发生在 Hal_Start/SysTick 之前，故在此只使能 DWT，不重置计数。 */
static bool can_deadline_begin(can_deadline_t *deadline, uint32_t timeout_ms)
{
    uint32_t core_hz = 0U;

    if ((hal_clock_get_freq(HAL_CLOCK_CORE, &core_hz) != HAL_OK) ||
        (core_hz < 1000U) || (timeout_ms == 0U) ||
        (timeout_ms > (0x7FFFFFFFUL / (core_hz / 1000U)))) {
        return false;
    }
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    deadline->start_cycles = DWT->CYCCNT;
    deadline->limit_cycles = (core_hz / 1000U) * timeout_ms;
    deadline->polls = 0U;
    return true;
}

/* 自旋上限只防计数器异常停滞，不把循环次数解释为毫秒。 */
static bool can_deadline_expired(void *context)
{
    can_deadline_t *deadline = context;

    deadline->polls++;
    return ((DWT->CYCCNT - deadline->start_cycles) >= deadline->limit_cycles) ||
           (deadline->polls >= HAL_CAN_MODE_SPIN_LIMIT);
}

/** @brief 在调用方的同一预算内等待 LPMACK；失败不宣称硬件已停止。 */
static bool can_wait_lpmack(FlexCanRegType *reg, bool want, can_deadline_t *deadline)
{
    while (FlexCanReg_GetLowPowerAck(reg) != want) {
        if (can_deadline_expired(deadline)) {
            return false;
        }
    }
    return !can_deadline_expired(deadline);
}

/** @brief 在调用方的同一预算内等待 FRZACK 撤销。 */
static bool can_wait_frzack_clear(FlexCanRegType *reg, can_deadline_t *deadline)
{
    while (FlexCanReg_GetFreezeAck(reg) != 0U) {
        if (can_deadline_expired(deadline)) {
            return false;
        }
    }
    return !can_deadline_expired(deadline);
}

/**
 * @brief 设置 listen-only 模式（只收不发）
 * @param [in] self 实例对象
 * @param [in] enable 真为只收不发，假为恢复正常收发
 * @retval HAL_OK 已写入且回读一致
 * @retval HAL_ERR_NOT_READY 未初始化，或驱动没有寄存器基址
 * @retval HAL_ERR_HARDWARE 写入值与回读值不一致
 * @note 只改模式位，不改变 run/stop：调用方仍需 @ref hal_can_start 才参与总线。
 */
static hal_status_t can_set_listen_only(hal_can_t *self, bool enable)
{
    FlexCanRegType *reg = s_ctx.drv.flexCanReg;
    uint32_t        want;

    if ((self == NULL) || (self->initialized == 0U) || (reg == NULL)) {
        return HAL_ERR_NOT_READY;
    }
    want = (enable != false) ? 1U : 0U;

    FlexCanReg_SetListenOnlyModeEna(reg, (uint8_t)want);
    __DSB();    /* 确保写入在随后回读前到达外设（同 hal_cache_cvm014x.c 的做法） */

    if ((uint32_t)FlexCanReg_GetListenOnlyModeEna(reg) != want) {
        return HAL_ERR_HARDWARE;
    }
    return HAL_OK;
}

/**
 * @brief 真正停住 FlexCAN 控制器
 * @param [in] self 实例对象
 * @retval HAL_OK 已确认停住
 * @retval HAL_ERR_TIMEOUT `LPMACK` 未在 @ref HAL_CAN_MODE_TIMEOUT_MS 内响应
 * @retval HAL_ERR_NOT_INIT 驱动未绑定寄存器
 * @note 返回失败时硬件状态未知：调用方不得再声称控制器可用，应走复位流程。
 */
static hal_status_t can_hw_stop(hal_can_t *self)
{
    FlexCanRegType *reg = s_ctx.drv.flexCanReg;
    can_deadline_t deadline;

    HAL_UNUSED(self);
    if (reg == NULL) {
        return HAL_ERR_NOT_INIT;
    }
    if (!can_deadline_begin(&deadline, HAL_CAN_MODE_TIMEOUT_MS)) {
        return HAL_ERR_NOT_READY;
    }
    FlexCanReg_SetModuleDisable(reg, true);
    if (!can_wait_lpmack(reg, true, &deadline)) {
        return HAL_ERR_TIMEOUT;
    }
    return HAL_OK;
}

/**
 * @brief 了结所有在途发送请求
 * @param [in] self 实例对象
 * @note 回调在 stop 上下文执行：上层（CanIf）此时应把该 PDU 标记为"结果未知/待重发"。
 */
static void can_tx_terminate_all(hal_can_t *self)
{
    hal_can_ctx_t *ctx = &s_ctx;
    uint8_t k;

    for (k = 0U; k < ctx->tx_mb_num; k++) {
        uint8_t  mb    = (uint8_t)(ctx->tx_mb0 + k);
        uint32_t req_tok = ctx->tx_token[k];
        uint32_t id    = ctx->tx_id[k];
        bool     done;

        if (ctx->tx_state[k] == CAN_TX_SLOT_FREE) {
            continue;
        }

        /* 已完成但还没被 poll 确认的：这一帧确实发出去了，按成功确认 */
        done = (ctx->tx_state[k] == CAN_TX_SLOT_INFLIGHT) &&
               (FlexCanDrv_GetMsgObjFlag(&ctx->drv, mb) != 0U);

        if (done) {
            FlexCanDrv_ClearMsgObjFlag(&ctx->drv, mb);
            self->diag.tx_done_count++;
        } else {
            /* 未完成：先把邮箱交还软件（写 INACTIVE），再按"取消"上报 */
            can_tx_mb_release(&ctx->drv, mb);
            self->diag.tx_cancel_count++;
        }

        ctx->tx_state[k]     = CAN_TX_SLOT_FREE;
        ctx->tx_wait[k]      = 0U;
        ctx->tx_timed_out[k] = 0U;
        ctx->tx_id[k]        = 0U;
        ctx->tx_token[k]     = 0U;

        if (done) {
            hal_can_dispatch_tx_confirm((uint8_t)self->obj.instance, id, req_tok, HAL_OK);
        } else {
            hal_can_dispatch_tx_confirm((uint8_t)self->obj.instance, id, req_tok,
                                        HAL_ERR_CAN_CANCELLED);
        }
    }
}

/**
 * @brief 校验"请求波特率是否被位时序计算真正实现"
 * @param [in] bt 计算结果
 * @param [in] bus_clk 模块时钟(Hz)
 * @param [in] baudrate 目标波特率(bit/s)
 * @return true = 字段有效且实际波特率误差 ≤ 1%；false = 不可实现
 */
static bool can_bit_timing_ok(const FlexCanDrv_BitTimingType *bt,
                              uint32_t bus_clk, uint32_t baudrate)
{
    uint32_t quanta;
    uint32_t actual;
    uint32_t diff;

    if ((bt->prescalerDiv == 0U) || (bt->phaseSeg1 == 0U) ||
        (bt->phaseSeg2 == 0U) || (baudrate == 0U) || (bus_clk == 0U)) {
        return false;
    }
    quanta = 1U + bt->propSeg + bt->phaseSeg1 + bt->phaseSeg2;
    if (quanta == 0U) {
        return false;
    }
    actual = bus_clk / (bt->prescalerDiv * quanta);
    diff   = (actual > baudrate) ? (actual - baudrate) : (baudrate - actual);

    /* 1% 门限：diff × 100 ≤ baudrate（避免浮点） */
    return ((diff * 100U) <= baudrate);
}

/**
 * @brief 复核 SDK 配置是否真的落位
 * @param [in] reg 寄存器基址
 * @param [in] bt 期望的位时序（`FlexCanDrv_BitTimingCalc` 输出，字段均为 1 基）
 * @return true = 配置已落位；false = 不一致（调用方应判失败并停住模块）
 */
static bool can_verify_config(FlexCanRegType *reg, const FlexCanDrv_BitTimingType *bt)
{
    uint32_t cbt = reg->CBT;

    if (FlexCanReg_GetModuleDisable(reg) != 0U) {
        return false;   /* 仍处于模块关闭态：Configure 没走完 */
    }
    if (FlexCanReg_GetFreezeAck(reg) != 0U) {
        return false;   /* 仍冻结：Start 没成功 */
    }
    if (FlexCanReg_GetExtendedBitTimingEnable(reg) == 0U) {
        return false;   /* 扩展位时序未使能：字段语义不成立 */
    }
    if (((cbt & FLEXCAN_CBT_EPRESDIV_MASK) >> FLEXCAN_CBT_EPRESDIV_SHIFT) !=
        (bt->prescalerDiv - 1U)) {
        return false;
    }
    if (((cbt & FLEXCAN_CBT_ERJW_MASK) >> FLEXCAN_CBT_ERJW_SHIFT) !=
        (bt->resyncJumpWidth - 1U)) {
        return false;
    }
    if (((cbt & FLEXCAN_CBT_EPROPSEG_MASK) >> FLEXCAN_CBT_EPROPSEG_SHIFT) !=
        (bt->propSeg - 1U)) {
        return false;
    }
    if (((cbt & FLEXCAN_CBT_EPSEG1_MASK) >> FLEXCAN_CBT_EPSEG1_SHIFT) !=
        (bt->phaseSeg1 - 1U)) {
        return false;
    }
    if (((cbt & FLEXCAN_CBT_EPSEG2_MASK) >> FLEXCAN_CBT_EPSEG2_SHIFT) !=
        (bt->phaseSeg2 - 1U)) {
        return false;
    }
    return true;
}

/**
 * @brief 按 cfg 滤波表构造 MB 配置表(供 FlexCanDrv_Configure 统一配置)
 * @param [in] self 实例对象
 * @param [out] tbl MB 配置表输出(调用方提供, 容量 >= 返回值)
 * @return MB 配置条目数(= rx_n + tx_n, 即 cfg.msgNum)
 * @pre `self->mb_cfg`(或默认表)已通过前置校验: rx_filter 非空且项数 >=1。
 * @note `tx_n` 限在 1~@ref HAL_CAN_TX_MB_MAX: can_send 按轮换扫描空闲邮箱。
 */
static uint8_t can_build_mb_cfg(hal_can_t *self, FlexCanDrv_MsgCfgType *tbl)
{
    hal_can_ctx_t             *ctx = &s_ctx;
    const hal_can_mb_cfg_t    *mb  = (self->mb_cfg != NULL) ? self->mb_cfg : &s_default_mb;
    const hal_can_mb_filter_t *f;
    uint8_t rx_n;
    uint8_t tx_n;
    uint8_t i;
    FlexCanDrv_MsgCfgType *p;

    f    = mb->rx_filter;
    rx_n = (mb->rx_filter_num > CAN_RX_MB_LIMIT) ? CAN_RX_MB_LIMIT : mb->rx_filter_num;
    tx_n = (mb->tx_mb_num == 0U) ? 1U
                                 : ((mb->tx_mb_num > HAL_CAN_TX_MB_MAX) ? HAL_CAN_TX_MB_MAX
                                                                        : mb->tx_mb_num);

    ctx->rx_mb_num = rx_n;
    ctx->rx_filter = f;
    ctx->tx_mb_num = tx_n;
    ctx->tx_mb0    = rx_n;
    ctx->tx_mb1    = (uint8_t)(rx_n + ((tx_n > 1U) ? 1U : 0U));

    /* RX 邮箱段: 滤波表第 i 项原样落入 MB_i(id_type 决定 IDE 匹配) */
    for (i = 0U; i < rx_n; i++) {
        ctx->rx_is_ext[i] = (f[i].id_type == HAL_CAN_ID_EXT) ? 1U : 0U;
        p = &tbl[i];
        (void)memset(p, 0, sizeof(*p));
        p->msgBufId       = i;
        p->msgBufLen      = 1U;     /* 单邮箱: 深度 1 */
        p->msgId          = f[i].id;
        p->isExtMsgId     = (ctx->rx_is_ext[i] != 0U) ? true : false;
        p->intEnable      = true;   /* RX 需中断, ISR 收帧入软件队列 */
        p->msgType        = FLEXCANDRV_MSGTYPE_RX;
        p->dlc            = DLC_BYTE_8;

        p->individualMask = f[i].mask;
    }

    /* TX 邮箱: 紧随所有 RX 之后, 帧 ID 运行时填; 不开中断走轮询 */
    for (i = 0U; i < tx_n; i++) {
        p = &tbl[rx_n + i];
        (void)memset(p, 0, sizeof(*p));
        p->msgBufId       = (uint8_t)(rx_n + i);
        p->msgBufLen      = 1U;     /* 单邮箱: 深度 1 */
        p->intEnable      = false;  /* TX 走 GetMsgObjFlag 轮询, ISR 不处理 TX MB */
        p->msgType        = FLEXCANDRV_MSGTYPE_TX;
        p->dlc            = DLC_BYTE_8;
        p->individualMask = 0U;
    }

    return (uint8_t)(rx_n + tx_n);
}

/* 方法实现（vtable 目标，全部经 ctx_of 取私有态） */

/**
 * @brief 初始化 CAN 控制器(经典 CAN, 500k, MB 邮箱模式)
 * @param [in] self 实例对象
 * @return @ref hal_status_t
 * @retval HAL_OK 成功(重复调用幂等返回)
 * @retval HAL_ERR_NOT_SUPPORTED 使用了 FIFO 接收 / MB 数超出中断线覆盖
 * @retval HAL_ERR_PARAM 滤波表为空
 * @note 只初始化不启动, 中断在 start() 时才使能; 重置运行时状态时不清 obj/ops 冻结成员。
 * @note 逐实例差异全部取自 @ref hal_can_inst_tbl(`can_ram_num` / `rx_mb_max` / 寄存器 token)。
 */
static hal_status_t can_init(hal_can_t *self)
{
    FlexCanDrv_InitHwParType hw_par;

    FlexCanDrv_ControllerCfgType cfg;
    hal_can_ctx_t *ctx;
    const hal_can_mb_cfg_t *mb;
    uint8_t mb_total;
    uint32_t bus_clk;
    can_deadline_t deadline;

    (void)memset(&cfg, 0, sizeof(cfg));

    if (self->initialized != 0U) {
        return HAL_OK;   /* 幂等 */
    }

    ctx = &s_ctx;
    mb  = (self->mb_cfg != NULL) ? self->mb_cfg : &s_default_mb;

    if (mb->fifo_enable) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    if ((mb->rx_filter == NULL) || (mb->rx_filter_num == 0U)) {
        return HAL_ERR_PARAM;
    }
    if ((mb->rx_filter_num > CAN_RX_MB_LIMIT) || (mb->tx_mb_num > HAL_CAN_TX_MB_MAX)) {
        return HAL_ERR_NOT_SUPPORTED;   /* 容量不足：拒绝，不截断 */
    }
    mb_total = can_build_mb_cfg(self, s_mb_cfg_scratch);
    if (mb_total > (uint8_t)HAL_CAN_MB_IRQ_COVER) {
        return HAL_ERR_NOT_SUPPORTED;
    }

    if (mb->baudrate == 0U) {
        return HAL_ERR_PARAM;
    }
    bus_clk = can_bus_clock();
    if (bus_clk == 0U) {
        self->diag.last_error = HAL_ERR_HARDWARE;
        return HAL_ERR_HARDWARE;
    }

    hal_irq_disable(CAN_MB_IRQ);
    hal_irq_disable(CAN_BUS_IRQ);
    hal_irq_disable(CAN_ERR_IRQ);
    self->started  = 0U;
    self->tx_round = 0U;
    (void)memset(&self->diag, 0, sizeof(self->diag));
    (void)memset(ctx->tx_state, CAN_TX_SLOT_FREE, sizeof(ctx->tx_state));
    (void)memset(ctx->tx_wait, 0, sizeof(ctx->tx_wait));
    (void)memset(ctx->tx_timed_out, 0, sizeof(ctx->tx_timed_out));
    (void)memset(ctx->tx_id, 0, sizeof(ctx->tx_id));
    (void)memset(ctx->tx_token, 0, sizeof(ctx->tx_token));
    (void)lwrb_init(&ctx->rx_rb, ctx->rx_storage, sizeof(ctx->rx_storage));

    ctx->busoff_latched = 0U;

    /* 初始化驱动对象(寄存器绑定) —— token 与 RAM 划分数取自本实例的硬件事实常量块 */
    hw_par.canInstanceIdx = (uint8_t)self->obj.instance;
    hw_par.canRamNum      = CAN_RAM_NUM;
    FlexCanDrv_Init(&ctx->drv, CAN_REG, PCC, SCG, SIM, &hw_par);

    FlexCanDrv_GetDefaultCfg(&cfg);
    cfg.clkSrc               = FLEXCANDRV_CLKSRC_CHICLK;
    cfg.fdEnable             = false;
    cfg.fdISOEnable          = false;   /* 经典 CAN, 不用 ISO CAN-FD 帧格式 */
    cfg.enhancefifoEnable    = false;
    cfg.msgBufDataLenSel     = FLEXCANDRV_MB_SIZE_BYTE_8;
    cfg.individualMaskEnable = true;
    cfg.loopbackEnable       = false;

    cfg.busoffIntEnable      = true;
    cfg.errorIntEnable       = true;
    cfg.warningIntEnable     = false;   /* 见下方屏蔽说明: 本项语义在 SDK 里是反的 */
    cfg.msgCfg               = s_mb_cfg_scratch;
    cfg.msgNum               = mb_total;
    FlexCanDrv_BitTimingCalc(&cfg.bitTiming, bus_clk, mb->baudrate,
                             7500U, 2500U, 0U);

    if (!can_bit_timing_ok(&cfg.bitTiming, bus_clk, mb->baudrate)) {
        self->diag.last_error = HAL_ERR_PARAM;
        return HAL_ERR_PARAM;
    }
    if (!can_deadline_begin(&deadline, HAL_CAN_MODE_TIMEOUT_MS)) {
        self->diag.last_error = HAL_ERR_NOT_READY;
        return HAL_ERR_NOT_READY;
    }
    if (!FlexCanDrv_ConfigureBounded(&ctx->drv, &cfg, can_deadline_expired, &deadline)) {
        /* PCC可能尚未解锁：不再访问未知时钟域，不调用任何无界清理。 */
        hal_irq_disable(CAN_MB_IRQ);
        hal_irq_disable(CAN_BUS_IRQ);
        hal_irq_disable(CAN_ERR_IRQ);
        self->diag.last_error = HAL_ERR_TIMEOUT;
        return HAL_ERR_TIMEOUT;
    }

    can_snap_regs();

    /* SDK失败已经显式返回；读回校验继续检查配置是否真实落位。 */
    if (!can_verify_config(ctx->drv.flexCanReg, &cfg.bitTiming)) {
        /* 仅请求停止，不追加第二份等待预算；实际硬件状态未知。 */
        FlexCanReg_SetModuleDisable(ctx->drv.flexCanReg, true);
        self->diag.last_error = HAL_ERR_HARDWARE;
        return HAL_ERR_HARDWARE;
    }

    FlexCanReg_SetErrorIntEnable(ctx->drv.flexCanReg, 1U);
    FlexCanReg_SetBusOffIntEnable(ctx->drv.flexCanReg, 1U);

    FlexCanReg_SetTxWarnIntEnable(ctx->drv.flexCanReg, 1U);
    FlexCanReg_SetWarningIntEnable(ctx->drv.flexCanReg, 1U);

    /* SDK配置末尾启动过控制器；交付HAL的初始化合同必须真实停止。 */
    FlexCanReg_SetModuleDisable(ctx->drv.flexCanReg, true);
    if (!can_wait_lpmack(ctx->drv.flexCanReg, true, &deadline)) {
        self->diag.last_error = HAL_ERR_TIMEOUT;
        return HAL_ERR_TIMEOUT;
    }
    self->initialized = 1U;
    return HAL_OK;
}

/**
 * @brief 反初始化: 停硬件 + 了结在途 + 解除回调订阅
 * @retval HAL_OK 已完全停住
 * @retval HAL_ERR_TIMEOUT 硬件停止握手超时（状态未知，调用方应复位）
 */
static hal_status_t can_deinit(hal_can_t *self)
{
    hal_can_ctx_t *ctx = &s_ctx;
    hal_status_t   rc;

    if (self->initialized == 0U) {
        return HAL_OK;
    }
    rc = can_stop(self);            /* 拒绝新请求 + 了结在途 + 停硬件 + 关中断 */
    (void)memset(ctx->rx_cb, 0, sizeof(ctx->rx_cb));
    self->initialized = 0U;
    self->started     = 0U;
    return rc;
}

/**
 * @brief 启动: 控制器进正常模式 + 使能中断
 * @param [in] self 实例对象
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @note 统一只使能 `0_15` 一条 MB 线（早期曾使能 6 条，其中 5 条未配 优先级 ⇒ 休眠隐患）。前提 `MB 数 ≤ 16` 由 `can_init` 校验。
 */
static hal_status_t can_start(hal_can_t *self)
{
    hal_can_ctx_t  *ctx;
    FlexCanRegType *reg;
    can_deadline_t deadline;

    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (self->started != 0U) {
        return HAL_OK;      /* 幂等：已在运行态 */
    }
    ctx = &s_ctx;
    reg = ctx->drv.flexCanReg;
    if (reg == NULL) {
        return HAL_ERR_NOT_INIT;
    }

    if (!can_deadline_begin(&deadline, HAL_CAN_MODE_TIMEOUT_MS)) {
        self->diag.last_error = HAL_ERR_NOT_READY;
        return HAL_ERR_NOT_READY;
    }

    /* 若上一次 stop 把模块置为 MDIS（低功耗停止态），必须先撤销， */
    if (FlexCanReg_GetModuleDisable(reg) != 0U) {
        FlexCanReg_SetModuleDisable(reg, false);
        if (!can_wait_lpmack(reg, false, &deadline)) {
            self->diag.last_error = HAL_ERR_TIMEOUT;
            return HAL_ERR_TIMEOUT;     /* 模块未退出停止态：不可用 */
        }
    }
    FlexCanReg_SetFreezeMode(reg, false);
    FlexCanReg_SetHaltMode(reg, false);
    if (!can_wait_frzack_clear(reg, &deadline)) {
        self->diag.last_error = HAL_ERR_TIMEOUT;
        return HAL_ERR_TIMEOUT;     /* 控制器仍在冻结态：不可用，调用方应复位 */
    }

    ctx->busoff_latched = 0U;

    hal_irq_clear_pending(CAN_MB_IRQ);
    hal_irq_enable(CAN_MB_IRQ);
    hal_irq_clear_pending(CAN_BUS_IRQ);
    hal_irq_enable(CAN_BUS_IRQ);
    hal_irq_clear_pending(CAN_ERR_IRQ);
    hal_irq_enable(CAN_ERR_IRQ);

    self->started = 1U;

    self->start_gen++;
    return HAL_OK;
}

/**
 * @brief 停止: 了结在途请求 + 真正停住控制器 + 关中断（可再次 start）
 * @retval HAL_OK 已停住（硬件确认）
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_TIMEOUT 硬件未在时限内进入低功耗（状态未知，应复位）
 * @note `initialized` 保持为 1 —— 允许再次 `start`（与头文件契约一致）。
 * @note 返回 TIMEOUT 时不得把控制器视为 STOPPED：调用方应走 `hal_can_soft_reset_ch()`，本层已把 `last_error` 置为该错误码。
 * @note 第②步的回调发生在 stop 上下文，上层需按"结果未知/待重发"处理。
 */
static hal_status_t can_stop(hal_can_t *self)
{
    hal_status_t rc;

    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    self->started = 0U;             /* ① 先拒绝新请求 */
    can_tx_terminate_all(self);     /* ② 了结在途 */
    rc = can_hw_stop(self);         /* ③ 有界停硬件 */

    hal_irq_disable(CAN_MB_IRQ);
    hal_irq_disable(CAN_BUS_IRQ);
    hal_irq_disable(CAN_ERR_IRQ);

    if (rc != HAL_OK) {
        self->diag.last_error = rc;
    }
    return rc;
}

/**
 * @brief 非阻塞发送一帧（两个入口共用的实现：未跟踪 / 带令牌）
 * @param [in] self 实例对象
 * @param [in] frame 待发帧(id/id_type/dlc/data)
 * @param [in] req_token 请求令牌；@ref HAL_CAN_TOKEN_NONE 表示不跟踪
 * @return @ref hal_status_t
 * @retval HAL_ERR_PARAM 帧参数非法（含帧类型枚举非法、标准帧 ID > 0x7FF）
 * @retval HAL_ERR_NOT_READY 未 start
 * @retval HAL_ERR_CAN_TX_FULL 无空闲 TX 邮箱(不等待、不覆盖)
 * @note TX MB 不开完成中断, 复用邮箱前由本函数清除其完成标志(IFLAG)
 * @note 单所有者：本函数与 poll/stop 必须由同一任务串行调用。短临界区只防任务级抢占，不屏蔽 CAN 中断 （ISR 不触碰 TX 状态字段）。
 * @note 令牌重复检查与"选槽+写元数据+置 RESERVED"在同一临界区内完成： 分开做会让另一个调用者在两次检查之间用同一令牌占到槽位。
 */
static hal_status_t can_send_impl(hal_can_t *self, const hal_can_frame_t *frame,
                                  uint32_t req_token)
{
    hal_can_ctx_t *ctx = &s_ctx;
    /* memset 兜底: CfgMsgObj/SetTxMsg 只读部分字段, 其余字段不给栈垃圾进邮箱 */
    FlexCanDrv_MsgObjType msg_obj;
    FlexCanDrv_MsgCfgType mb_cfg;
    (void)memset(&msg_obj, 0, sizeof(msg_obj));
    (void)memset(&mb_cfg, 0, sizeof(mb_cfg));
    uint8_t  mb;
    uint8_t  slot;
    uint8_t  k;
    bool     dup = false;

    if (!can_frame_check(frame)) {
        return HAL_ERR_PARAM;
    }
    if (self->started == 0U) {
        return HAL_ERR_NOT_READY;
    }

    if (can_is_busoff()) {
        self->diag.last_error = HAL_ERR_CAN_BUS_OFF;
        return HAL_ERR_CAN_BUS_OFF;
    }

    hal_irq_critical_enter();

    if (req_token != HAL_CAN_TOKEN_NONE) {
        for (k = 0U; k < ctx->tx_mb_num; k++) {
            if ((ctx->tx_state[k] != CAN_TX_SLOT_FREE) &&
                (ctx->tx_token[k] == req_token)) {
                dup = true;
                break;
            }
        }
    }
    slot = dup ? 0xFFU : can_tx_slot_alloc(ctx->tx_state, ctx->tx_mb_num, &self->tx_round);
    if (slot != 0xFFU) {
        ctx->tx_token[slot]     = req_token;
        ctx->tx_id[slot]        = frame->id;
        ctx->tx_wait[slot]      = hal_systick_ms();
        ctx->tx_timed_out[slot] = 0U;
        ctx->tx_state[slot]     = CAN_TX_SLOT_RESERVED;
    }
    hal_irq_critical_exit();

    if (dup) {
        /* 编程 bug（上层发号重复），不是总线故障：不动 TX_FULL 计数， */
        return HAL_ERR_PARAM;
    }
    if (slot == 0xFFU) {
        self->diag.tx_busy_count++;
        self->diag.last_error = HAL_ERR_CAN_TX_FULL;
        return HAL_ERR_CAN_TX_FULL;     /* 不等待、不覆盖 */
    }
    mb = (uint8_t)(ctx->tx_mb0 + slot);

    /* GetMsgObjFlag 语义是"上一帧收/发已完成"(SDK 约定置位后需手动清除), */
    if (FlexCanDrv_GetMsgObjFlag(&ctx->drv, mb) != 0U) {
        FlexCanDrv_ClearMsgObjFlag(&ctx->drv, mb);
    }

    mb_cfg.msgBufId   = mb;
    mb_cfg.msgId      = frame->id;

    mb_cfg.isExtMsgId = (frame->id_type == HAL_CAN_ID_EXT) ? true : false;
    mb_cfg.msgType    = FLEXCANDRV_MSGTYPE_TX;
    mb_cfg.dlc        = (FlexCanDrv_DLCType)frame->dlc;   /* SDK 枚举 ← HAL 的 DLC 字节 */
    FlexCanDrv_CfgMsgObj(&ctx->drv, &mb_cfg, mb);

    msg_obj.msgBufId = mb;
    msg_obj.dlc      = frame->dlc;
    (void)memcpy(msg_obj.data, frame->data, frame->dlc);

    FlexCanDrv_SetTxMsg(&ctx->drv, &msg_obj);
    FlexCanDrv_TransmitMsg(&ctx->drv, &msg_obj);

    /* 硬件请求已提交 ⇒ RESERVED → INFLIGHT；此后才允许 poll 监督它 */
    ctx->tx_state[slot] = CAN_TX_SLOT_INFLIGHT;

    self->diag.tx_count++;

    if (ctx->busoff_latched == 0U) {
        self->diag.last_error = HAL_OK;   /* 受理成功（≠已上总线, 见 hal_can.h 契约） */
    }
    return HAL_OK;
}

/**
 * @brief 发送一帧（未跟踪入口，vtable `send`）
 * @param [in] self 实例对象
 * @param [in] frame 待发帧
 * @return 同 @ref can_send_impl
 * @note 与带令牌入口共用同一套邮箱分配，不建立第二条发送路径； 其确认的令牌恒为 @ref HAL_CAN_TOKEN_NONE（上层据此识别"不归我管"）。
 */
static hal_status_t can_send(hal_can_t *self, const hal_can_frame_t *frame)
{
    return can_send_impl(self, frame, HAL_CAN_TOKEN_NONE);
}

/**
 * @brief 带令牌发送一帧（vtable `send_tracked`）
 * @param [in] self 实例对象
 * @param [in] frame 待发帧
 * @param [in] req_token 请求令牌，不得为 @ref HAL_CAN_TOKEN_NONE
 * @return 同 @ref can_send_impl
 * @retval HAL_ERR_PARAM 令牌为 0
 * @note 失败返回（含 TX_FULL / BUS_OFF / NOT_READY / 令牌重复）不产生 该令牌的任何确认；只有 `HAL_OK` 的请求才会在之后收到恰好一次。
 */
static hal_status_t can_send_tracked(hal_can_t *self, const hal_can_frame_t *frame,
                                     uint32_t req_token)
{
    if (req_token == HAL_CAN_TOKEN_NONE) {
        return HAL_ERR_PARAM;
    }
    return can_send_impl(self, frame, req_token);
}

/**
 * @brief TX 完成异步确认（非阻塞，每圈由 can_poll 调用）
 * @param [in] self 实例对象
 * @note 本函数替代原 `can_send()` 内的同步自旋：无等待、无循环上限。
 * @note 确认走轮询而非中断，与 AUTOSAR `Can_MainFunction_Write()` 同义。
 */
static void can_tx_confirm(hal_can_t *self)
{
    hal_can_ctx_t *ctx = &s_ctx;
    uint8_t k;

    for (k = 0U; k < ctx->tx_mb_num; k++) {
        uint8_t  mb = (uint8_t)(ctx->tx_mb0 + k);
        uint32_t t0 = ctx->tx_wait[k];

        if (ctx->tx_state[k] != CAN_TX_SLOT_INFLIGHT) {
            continue;
        }

        if (FlexCanDrv_GetMsgObjFlag(&ctx->drv, mb) != 0U) {
            uint32_t done_id    = ctx->tx_id[k];
            uint32_t done_token = ctx->tx_token[k];

            FlexCanDrv_ClearMsgObjFlag(&ctx->drv, mb);
            ctx->tx_state[k]     = CAN_TX_SLOT_FREE;
            ctx->tx_wait[k]      = 0U;
            ctx->tx_timed_out[k] = 0U;
            ctx->tx_id[k]        = 0U;
            ctx->tx_token[k]     = 0U;
            self->diag.tx_done_count++;

            hal_can_dispatch_tx_confirm((uint8_t)self->obj.instance, done_id,
                                        done_token, HAL_OK);
        } else if (hal_systick_elapsed(t0, HAL_CAN_TX_CONFIRM_TIMEOUT_MS)) {
            if (ctx->tx_timed_out[k] == 0U) {
                uint32_t timed_out_id    = ctx->tx_id[k];
                uint32_t timed_out_token = ctx->tx_token[k];

                ctx->tx_timed_out[k] = 1U;
                self->diag.tx_timeout_count++;
                can_snap_regs();

                can_tx_mb_release(&ctx->drv, mb);
                ctx->tx_state[k] = CAN_TX_SLOT_FREE;
                ctx->tx_wait[k]  = 0U;
                ctx->tx_id[k]    = 0U;
                ctx->tx_token[k] = 0U;

                hal_can_dispatch_tx_confirm((uint8_t)self->obj.instance, timed_out_id,
                                            timed_out_token, HAL_ERR_CAN_TX_FULL);
            }
        } else {
            /* 未超时：继续等待 */
        }
    }
}

/**
 * @brief 主循环轮询: TX 确认 → 接收分发（单次有预算）
 * @param [in] self 实例对象
 * @details 无注册回调时清空队列(只计数不消费); 回调在任务上下文执行(非中断), 符合异步回调统一契约。
 */
static void can_poll(hal_can_t *self)
{
    hal_can_ctx_t *ctx = &s_ctx;
    hal_can_rx_event_t ev;
    uint8_t i;
    uint8_t budget;
    uint8_t has_cb = 0U;

    /* TX 完成异步确认 —— 必须在接收分发之前, 保证发送邮箱及时回收 */
    can_tx_confirm(self);

    for (i = 0U; i < HAL_CAN_RX_CB_MAX; i++) {
        if (ctx->rx_cb[i] != NULL) {
            has_cb = 1U;
            break;
        }
    }

    for (budget = 0U; budget < HAL_CAN_RX_POLL_BUDGET; budget++) {
        if (!can_rx_event_pop(&ctx->rx_rb, &ev)) {
            break;      /* 队列已空 */
        }
        if (has_cb == 0U) {
            self->diag.rx_drop_nocb_count++;
            continue;
        }

        for (i = 0U; i < HAL_CAN_RX_CB_MAX; i++) {
            if (ctx->rx_cb[i] != NULL) {
                ctx->rx_cb[i](&ev);
            }
        }
    }
}

/**
 * @brief 注册接收回调(最多 HAL_CAN_RX_CB_MAX 个, 重复注册忽略, 槽满忽略)
 * @param [in] self 实例对象
 * @param [in] callback 回调函数; 传 NULL 无操作
 */
static void can_set_rx_callback(hal_can_t *self, hal_can_rx_callback_t callback)
{
    hal_can_ctx_t *ctx = &s_ctx;
    uint8_t i;

    if (callback == NULL) {
        return;
    }
    for (i = 0U; i < HAL_CAN_RX_CB_MAX; i++) {
        if (ctx->rx_cb[i] == callback) {
            return;   /* 重复注册: 忽略 */
        }
        if (ctx->rx_cb[i] == NULL) {
            ctx->rx_cb[i] = callback;
            return;
        }
    }
    /* 槽满: 忽略 */
}

/** @brief 导出诊断计数快照(收发/丢帧/错误/last_error) */
static void can_get_diag(hal_can_t *self, hal_can_diag_t *diag)
{
    if (diag != NULL) {
        hal_irq_critical_enter();   /* 只对任务级并发有效；ISR 穿透属已知限制 */
        *diag = self->diag;
        hal_irq_critical_exit();
    }
}

/**
 * @brief 读取控制器错误状态（ACTIVE / PASSIVE / BUSOFF）
 * @param [in] self 实例对象
 * @return 错误状态 @ref hal_can_error_state_t
 * @note 不依赖任何软件计数 —— 因此错误中断被屏蔽时本函数依然准确， 这正是它相对 `diag.busoff_count` 的价值（后者会恒为 0，造成"假健康"）。
 * @note 语义对齐 AUTOSAR `Can_GetControllerErrorState()`； 只读寄存器，无阻塞、无副作用，可在任务/诊断/健康判据任意上下文调用。
 */
static hal_can_error_state_t can_get_error_state(hal_can_t *self)
{
    FlexCanRegType *reg = s_ctx.drv.flexCanReg;
    uint32_t        flt;

    if (reg == NULL) {
        return HAL_CAN_ERRORSTATE_BUSOFF;   /* 驱动未初始化: 保守判为不可发送 */
    }

    flt = (reg->ESR1 & FLEXCAN_ESR1_FLTCONF_MASK) >> FLEXCAN_ESR1_FLTCONF_SHIFT;

    if (flt == 1U) {
        return HAL_CAN_ERRORSTATE_PASSIVE;
    }
    if (flt == 2U) {
        return HAL_CAN_ERRORSTATE_BUSOFF;
    }
    return HAL_CAN_ERRORSTATE_ACTIVE;       /* 0=Active; 3=reserved 按 Active 容错 */
}

/**
 * @brief 读取关键寄存器实时快照(原始值, 'can reg' 命令负责位域分解)
 * @param [in] self 实例对象
 * @param [out] regs 寄存器快照输出(传 NULL 无操作)
 */
void hal_can0_cvm014x_get_dbg(hal_can_cvm014x_dbg_t *out)
{
    FlexCanRegType *reg = s_ctx.drv.flexCanReg;
    hal_can_ctx_t  *ctx = &s_ctx;

    if (out != NULL) {
        hal_irq_critical_enter();
        out->hist       = s_ctx.snap;
        out->err_status = s_ctx.err_status;
        hal_irq_critical_exit();
        out->live.mcr      = reg->MCR;
        out->live.ctrl1    = reg->CTRL1;
        out->live.cbt      = reg->CBT;
        out->live.ecr      = reg->ECR;
        out->live.esr1     = reg->ESR1;
        out->live.iflag1   = reg->IFLAG1;

        out->live.iflag2   = FlexCanReg_GetMsgBufInterruptFlagReg(reg, 1U);
        out->live.imask1   = reg->IMASK1;
        out->live.rxmgmask = reg->RXMGMASK;

        {
            volatile const uint32_t *mb = (volatile const uint32_t *)(uint32_t)FlexCanReg_GetMsgBufferStartAddr(reg);

            out->live.tx_mbno[0] = ctx->tx_mb0;
            out->live.tx_mbno[1] = ctx->tx_mb1;
            out->live.tx_cs[0]   = mb[(uint32_t)ctx->tx_mb0 * 4U];
            out->live.tx_id[0]   = mb[(uint32_t)ctx->tx_mb0 * 4U + 1U];
            out->live.tx_cs[1]   = mb[(uint32_t)ctx->tx_mb1 * 4U];
            out->live.tx_id[1]   = mb[(uint32_t)ctx->tx_mb1 * 4U + 1U];
        }
    }
}

/* 先锁定物理邮箱的控制字，再按实际 ID 和 IDE 映射逻辑邮箱。 */
static void can_rx_isr_collect(hal_can_t *self)
{
    hal_can_ctx_t *ctx = &s_ctx;
    uint8_t i;
    uint8_t rx_total = ctx->rx_mb_num;

    for (i = 0U; i < rx_total; i++) {
        if (FlexCanDrv_GetMsgObjFlag(&ctx->drv, i) != 0U) {
            FlexCanDrv_MsgObjType msg_obj;
            hal_can_rx_event_t    ev;
            uint32_t cs;
            bool is_ext;

            ev.rx_at_ms = hal_systick_ms();
            ev.controller = (uint8_t)self->obj.instance;
            cs = can_read_rx_cs(&ctx->drv, i);
            if (((cs & (MESSAGE_BUFFER_CS_RTR_MASK | MESSAGE_BUFFER_CS_EDL_MASK)) != 0U) ||
                (((cs & MESSAGE_BUFFER_CS_DLC_MASK) >> MESSAGE_BUFFER_CS_DLC_SHIFT) > HAL_CAN_MAX_DLC)) {
                /* 跳过 SDK 的数据搬运，仍需读 TIMER 解锁并清中断。 */
                (void)FlexCanReg_GetFreeRunningTimer(ctx->drv.flexCanReg);
                FlexCanDrv_ClearMsgObjFlag(&ctx->drv, i);
                self->diag.rx_invalid_count++;
                continue;
            }
            is_ext = (cs & MESSAGE_BUFFER_CS_IDE_MASK) != 0U;
            (void)memset(&msg_obj, 0, sizeof(msg_obj));
            msg_obj.msgBufId = i;
            FlexCanDrv_GetRxMsg(&ctx->drv, &msg_obj);
            FlexCanDrv_ClearMsgObjFlag(&ctx->drv, i);
            ev.mb = hal_can_rx_match_mb(ctx->rx_filter, ctx->rx_mb_num,
                                        msg_obj.msgId, is_ext);
            ev.frame.id_type = is_ext ? HAL_CAN_ID_EXT : HAL_CAN_ID_STD;
            if ((ev.mb >= ctx->rx_mb_num) || (ctx->rx_filter[ev.mb].id_type != ev.frame.id_type)) {
                self->diag.rx_unmatched_count++;
                continue;
            }
            if (msg_obj.dlc > HAL_CAN_MAX_DLC) {
                self->diag.rx_invalid_count++;
                continue;
            }
            ev.frame.id = msg_obj.msgId;
            ev.frame.dlc = msg_obj.dlc;
            (void)memcpy(ev.frame.data, msg_obj.data, ev.frame.dlc);

            /* 队列满属**可观测故障**（上层跟不上）：计数 + 落错误码， */
            if (!can_rx_event_push(&ctx->rx_rb, &ev)) {
                self->diag.rx_drop_count++;
                self->diag.last_error = HAL_ERR_CAN_RX_OVERFLOW;
            } else {
                self->diag.rx_count++;
            }
        }
    }
}

/**
 * @brief 错误类中断处理体（两条向量线共用）
 * @param [in] self 实例对象
 * @note 勘误 DEVICE#1: 清除后不再回读确认(FlexCAN 错误标志为写 1 清除语义)。
 */
static void can_err_isr(hal_can_t *self)
{
    hal_can_ctx_t          *ctx = &s_ctx;
    FlexCanDrv_ErrStatusType err;
    uint32_t err_status = 0U;

    self->diag.error_count++;
    (void)FlexCanDrv_GetErrorStatusFlag(&ctx->drv, &err);

    /* busoff(官方 busoff demo 模式): 统计 + 置恢复请求(主循环 poll 一次性重新武装 */
    if (err.fltConfSts == FLEXCANDRV_FLTCONFSTS_BUSOFF) {
        self->diag.busoff_count++;
        /* 错误码不在本分支落 —— 统一在函数末尾按"bus-off 粘滞"规则收口， */

        (void)FlexCanDrv_ClearErrStatusFlag(&ctx->drv,
                                            FLEXCANDRV_ESR_STATUS_BOFFINT_MASK);
    } else {
        (void)FlexCanDrv_ClearErrStatusFlag(&ctx->drv,
                                            FLEXCANDRV_ERR_STATUS_MASK_ALL);
    }

    /* 汇总错误标志为位图(有错误位置 1) */
    if (err.bit1Err != 0U)   { err_status |= 0x0001U; }
    if (err.bit0Err != 0U)   { err_status |= 0x0002U; }
    if (err.ackErr  != 0U)   { err_status |= 0x0004U; }
    if (err.crcErr  != 0U)   { err_status |= 0x0008U; }
    if (err.formErr != 0U)   { err_status |= 0x0010U; }
    if (err.stuffErr != 0U)  { err_status |= 0x0020U; }
    if (err.errOvr  != 0U)   { err_status |= 0x0040U; }
    ctx->err_status = err_status;
    self->diag.last_error_event  = 1U;

    if ((err.fltConfSts == FLEXCANDRV_FLTCONFSTS_BUSOFF) || (ctx->busoff_latched != 0U)) {
        ctx->busoff_latched   = 1U;
        self->diag.last_error = HAL_ERR_CAN_BUS_OFF;
    } else {
        self->diag.last_error = HAL_ERR_HARDWARE;
    }
}

/* 方法表、实例对象、向量入口 */

/** @brief 三个实例共用的方法表（vtable 共享 const） */
static const hal_can_ops_t s_can_ops = {
    .init            = can_init,
    .deinit          = can_deinit,
    .start           = can_start,
    .stop            = can_stop,
    .send            = can_send,
    .poll            = can_poll,
    .set_rx_callback = can_set_rx_callback,
    .get_diag        = can_get_diag,
    .get_error_state = can_get_error_state,   /* vtable 末尾追加, 不破坏冻结顺序 */
    .send_tracked    = can_send_tracked,      /* T01：末尾追加（令牌由上层给） */
    .set_listen_only = can_set_listen_only,
};

/* 实例对象（`obj.name` 取本实例常量块；`obj.instance` = 本实例号） */
hal_can_t hal_can0 = {
    .obj         = { .name = CAN_NAME, .instance = 0U },
    .ops         = &s_can_ops,
    .initialized = 0U,
    .started     = 0U,
    .tx_round    = 0U,
    .diag        = { .last_error = HAL_OK },   /* 其余字段零初始化 */
    .mb_cfg      = NULL,
};

void CAN0_ORed_0_15_MB_Handler(void)
{
    can_rx_isr_collect(&hal_can0);
}

void CAN0_ORed_Handler(void)
{
    can_err_isr(&hal_can0);
}

void CAN0_Error_Handler(void)
{
    can_err_isr(&hal_can0);
}
