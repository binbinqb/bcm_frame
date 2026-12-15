/**
 * @file    rs2260.h
 * @brief   RS2260 8 选 1 模拟开关：组级选择协议（不含 COM 采样）
 *
 * @details 本驱动只做一件事：**把一组共享 A/B/C 的 RS2260 选通到第 ch 路**，
 *          并如实回答"这次选择是否可信、是否已经稳定"。
 *
 *          - COM 的 Dio/ADC 读取**不在这里**（[合同](../../../doc/bcm_frame/10-设计/器件与扩展芯片接入合同-V1.0.md) §9）：
 *            由路径执行器按 `cfg_io_mux_chip_t::com_resource` 执行，且必须先过 @ref rs2260_ready。
 *          - 资源独占（组锁/租期/隔离）**不在这里**（合同 4.1）：由 IoHwAb 资源表持有。
 *          - 驱动不自带时钟、不阻塞、不忙等：完成时刻由调用方在 @ref rs2260_select 返回**之后**取，
 *            再用 @ref rs2260_settle_from 登记。
 *
 * @section RS2260_TOKEN 选择证据（令牌）
 *          `{generation, selection_seq, channel}` 三元组标识"哪一次真实选择"。
 *          代际在 @ref rs2260_init / @ref rs2260_invalidate 后递增；序号在每次**真实执行**选择后递增
 *          （同通道幂等不递增）。登记与就绪校验都必须带令牌——旧登记不能套用到新选择上。
 *
 * @section RS2260_ORDER 选择顺序（硬合同）
 *          可控 INH 非空：全部拉高（断开）→ 写 C/B/A → 全部拉低（使能）。
 *          全部硬接 GND：直接写 C/B/A，过渡通道毛刺由 settle 与硬件评估覆盖。
 *          ABC 的写序不是合同；逐位翻转必然经过过渡通道，靠 INH 断开窗口与 settle 降低风险。
 *
 * @note    单调度者假设：内部状态是 static，非线程安全；多任务并发调用未定义。
 * @note    TIED 组没有可断开的脚：@ref rs2260_disable 只作废证据，**不能**声称物理断开。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @ingroup devices
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 首版：组级选择 + 选择证据令牌 + 8 态就绪 + 受控失效；COM 采样不在本驱动 |
 */
#ifndef RS2260_H
#define RS2260_H

#include <stdbool.h>
#include <stdint.h>

#include "hal_dio.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 无效通道 / 无效引脚标记 */
#define RS2260_CH_NONE       (0xFFU)
/** @brief 失败定位：不适用 */
#define RS2260_PIN_NONE      (0xFFU)
/** @brief 失败定位：地址线 A */
#define RS2260_PIN_ADDR_A    (0xF0U)
/** @brief 失败定位：地址线 B */
#define RS2260_PIN_ADDR_B    (0xF1U)
/** @brief 失败定位：地址线 C */
#define RS2260_PIN_ADDR_C    (0xF2U)
/** @brief 失败定位：组共用 INH */
#define RS2260_PIN_INH_GROUP (0xFEU)
/* 0x00~0x7F：片下标（PER_CHIP 模式下该片的 INH） */

/** @brief 组状态（只表达"本地证据是否有效"） */
typedef enum {
    RS2260_ST_IDLE = 0,     /**< 未选通（含 disable 后） */
    RS2260_ST_SELECTED = 1, /**< 已选通：可能未登记/未到期 */
    RS2260_ST_UNKNOWN = 2,  /**< 选择过程中失败，硬件状态未知 */
} rs2260_state_t;

/** @brief 失败阶段（用于事后定位，不是控制输入） */
typedef enum {
    RS2260_STEP_NONE = 0,    /**< 无失败 */
    RS2260_STEP_DIS_INH = 1, /**< 断开 INH 阶段 */
    RS2260_STEP_ABC_A = 2,   /**< 写地址 A */
    RS2260_STEP_ABC_B = 3,   /**< 写地址 B */
    RS2260_STEP_ABC_C = 4,   /**< 写地址 C */
    RS2260_STEP_EN_INH = 5,  /**< 使能 INH 阶段 */
    RS2260_STEP_CLEANUP = 6, /**< 收尾（拉高 INH）阶段 */
} rs2260_step_t;

/** @brief 就绪判定结果（**不要压成 bool**：五种失败处置完全不同） */
typedef enum {
    RS2260_READY_OK = 0,        /**< 已稳定，可以读 COM */
    RS2260_READY_NOT_INIT = 1,  /**< 驱动未初始化 */
    RS2260_READY_BAD_ARG = 2,   /**< gid/token 为空或越界 */
    RS2260_READY_NO_SELECTION = 3, /**< 从未选通，或已 disable / invalidate */
    RS2260_READY_STALE = 4,     /**< 令牌与当前选择不符（旧证据） */
    RS2260_READY_NOT_MARKED = 5,/**< 选了但没登记完成时刻 */
    RS2260_READY_NOT_SETTLED = 6,/**< 已登记、未到期 */
    RS2260_READY_UNKNOWN = 7,   /**< 选择失败，硬件状态未知 */
} rs2260_ready_t;

/** @brief 选择证据（由 select 输出；登记与校验都要带） */
typedef struct {
    uint16_t generation;    /**< 代际：init / invalidate 后递增 */
    uint16_t selection_seq; /**< 每次真实执行选择递增；同通道幂等不递增 */
    uint8_t  channel;       /**< 0~7；无效时 RS2260_CH_NONE */
    uint8_t  reserved;      /**< 对齐保留（0） */
} rs2260_token_t;

/** @brief 软件证据快照（只陈述事实，不发号施令） */
typedef struct {
    uint16_t generation;        /**< 当前代际 */
    uint16_t selection_seq;     /**< 当前选择序号 */
    uint8_t  state;             /**< @ref rs2260_state_t */
    uint8_t  channel;           /**< 当前通道；RS2260_CH_NONE=无效 */
    uint8_t  fail_step;         /**< @ref rs2260_step_t */
    uint8_t  fail_pin;          /**< @ref RS2260_PIN_NONE 或片下标/地址线标记 */
    uint8_t  disconnect_proven; /**< 1=已把所有可控 INH 拉高；0=TIED 或无证据 */
    int16_t  main_error;        /**< 失败调用的完整 HAL 码（不截断） */
    int16_t  cleanup_error;     /**< 收尾错误，独立保留，不覆盖 main_error */
    uint32_t marked_at_us;      /**< 登记的完成时刻；0 表示未登记（另看 state） */
} rs2260_status_t;

/**
 * @brief 初始化：校验 cfg 自洽、把可控 INH 全部拉高、建立空证据
 *
 * @retval HAL_OK 成功（零组时也成功，且不产生任何 HAL 调用）
 * @retval HAL_ERR_ALREADY_INIT 已初始化（**不改变任何既有证据**）
 * @retval HAL_ERR_PARAM cfg 不自洽（区间越界/重叠、INH 模式与字段不符、settle=0、掩码=0）
 * @retval HAL_ERR_HARDWARE 拉高 INH 失败（此时**未**建立初始化状态，允许重试）
 *
 * @pre  Port 已初始化；A/B/C 与 INH 引脚已由 Port 配置为输出
 */
hal_status_t rs2260_init(void);

/**
 * @brief 选通组内第 @p ch 路（组内所有片同时生效）
 *
 * @param[in]  gid 组下标（cfg 表下标）
 * @param[in]  ch  0~7，且必须在组通道掩码内
 * @param[out] tok 成功时写入选择证据；失败时置 channel=RS2260_CH_NONE
 *
 * @retval HAL_OK 选通成功（不代表已稳定，稳定要 settle_from + ready）
 * @retval HAL_ERR_PARAM 参数非法/通道不在掩码内
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_HARDWARE 任一写失败：状态转 UNKNOWN、证据作废、已做有界收尾
 *
 * @note 同通道重复调用是幂等：**零 GPIO 写、序号不变、原登记不变**。
 * @note 失败后必须重新执行完整序列，**禁止**命中同通道免写。
 */
hal_status_t rs2260_select(uint8_t gid, uint8_t ch, rs2260_token_t *tok);

/**
 * @brief 登记"选择动作真实完成"的时刻
 *
 * @param[in] gid     组下标
 * @param[in] tok     必须与当前 generation + selection_seq + channel 完全一致
 * @param[in] done_us 调用方在 @ref rs2260_select 返回**之后**取得的时刻（µs）
 *
 * @retval HAL_OK 登记成功
 * @retval HAL_ERR_NOT_READY 令牌与当前选择不符（旧证据/已失效）
 * @retval HAL_ERR_PARAM 参数非法
 *
 * @warning 只有 ms 分辨率时**不得**直接 `ms*1000`：用 @ref rs2260_settle_ms_ticks 取保守 tick 数。
 */
hal_status_t rs2260_settle_from(uint8_t gid, const rs2260_token_t *tok, uint32_t done_us);

/**
 * @brief 判定"现在能不能读 COM"
 *
 * @param[in] gid  组下标
 * @param[in] tok  选择证据
 * @param[in] now_us 当前时刻（µs）
 * @return @ref rs2260_ready_t
 */
rs2260_ready_t rs2260_ready(uint8_t gid, const rs2260_token_t *tok, uint32_t now_us);

/**
 * @brief 便利接口：等价于 `rs2260_ready(...) == RS2260_READY_OK`
 */
bool rs2260_is_ready(uint8_t gid, const rs2260_token_t *tok, uint32_t now_us);

/**
 * @brief 断开：把所有**可控** INH 拉高，并作废选择证据
 *
 * @retval HAL_OK 所有可控 INH 已拉高（TIED 组：没有任何写，`disconnect_proven` 仍为 0）
 * @retval HAL_ERR_HARDWARE 有写失败：状态转 UNKNOWN、证据仍作废、错误保留
 *
 * @warning TIED 组**物理上无法断开**；返回 OK 只代表"没有可做的动作"，不代表已断开。
 */
hal_status_t rs2260_disable(uint8_t gid);

/**
 * @brief 受控失效：代际++、证据全部作废（掉电 / Port 重配 / 受控恢复后由上层调用）
 * @note  不写任何硬件。
 */
hal_status_t rs2260_invalidate(uint8_t gid);

/** @brief 读取软件证据快照 */
hal_status_t rs2260_get_status(uint8_t gid, rs2260_status_t *st);

/**
 * @brief ms 时基的保守 settle tick 数
 *
 * @details `ceil(settle_us / 1000) + 1`：多出的 1 tick 补偿"写在 tick 边界前完成、
 *          下一 tick 才检查"的量化误差。只有 ms 时钟的调用方必须用它，不能 `ms*1000`。
 *
 * @param[in] settle_us 稳定时间（µs）；0 返回 0（配置错误由 init 拒绝）
 * @return 需要等待的 ms tick 数
 */
uint32_t rs2260_settle_ms_ticks(uint16_t settle_us);

#ifdef __cplusplus
}
#endif

#endif /* RS2260_H */
