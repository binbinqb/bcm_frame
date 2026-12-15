/**
 * @file    hal_can.c
 * @brief   CAN 框架层 — MCU 侧通道批量调度
 * @author  binbina
 * @version 2.2.1
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | 2.1.0 | 2026-10-27 | binbina | 按《hal_can 专项评审》CAN-01：软复位路径不再因 `hal_can_stop()` 超时提前返回 —— 停止失败恰恰说明控制器异常，**必须继续做模块复位**才是恢复手段；同时补文件头修改记录（评审 §5 欠项） |
 * | 2.2.0 | 2026-10-27 | binbina | T01/T03：本文件成为**发送确认回调的唯一存放点** —— 新增 `hal_can_set_tx_confirm()`（幂等注册、拒绝第二所有者）与内部接缝 `hal_can_dispatch_tx_confirm()`；弱符号 `CanIf_TxConfirmation` 撤销 |
 * @ingroup hal_can
 * | V2.2.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_can.h"
#include "hal_can_priv.h"
#include "periph/cfg_can.h"
#include "hal_reset.h"   /* 外设模块软复位(R-3 移交场景: 跳转前复位 CAN 外设) */

/**
 * @brief 启动所有使能的 CAN 通道(仅 MCU 侧)
 * @retval HAL_OK 全部成功；@ref HAL_ERR_HARDWARE 至少一个失败
 * @note 应在 hal_port_init() 之后调用(引脚已配复用)。
 */
hal_status_t hal_can_start_all(void)
{
    uint8_t      i;
    hal_status_t ret = HAL_OK;

    for (i = 0U; i < CFG_CAN_COUNT; i++) {
        const cfg_can_channel_t *ch = &cfg_can_channels[i];

        if ((ch->bus == NULL) || (ch->enabled == 0U)) {
            continue;
        }
        /* 注入 MB/FIFO/波特率配置到 bus 对象(适配层 init 时读取, NULL 则走默认) */
        ch->bus->mb_cfg = ch->mb;

        if (hal_can_init(ch->bus) != HAL_OK) {
            ret = HAL_ERR_HARDWARE;
            continue;   /* init 失败无需再 start */
        }
        if (hal_can_start(ch->bus) != HAL_OK) {
            ret = HAL_ERR_HARDWARE;
        }
    }
    return ret;
}

/**
 * @brief 停止所有使能的 CAN 通道(仅 MCU 侧, 关中断)
 * @retval HAL_OK 全部成功；@ref HAL_ERR_HARDWARE 至少一个失败
 * @note 片外收发器不受影响; 需要一并低功耗时由调用方另调 trcv_set_all_mode()。
 */
hal_status_t hal_can_stop_all(void)
{
    uint8_t      i;
    hal_status_t ret = HAL_OK;

    for (i = 0U; i < CFG_CAN_COUNT; i++) {
        const cfg_can_channel_t *ch = &cfg_can_channels[i];

        if ((ch->bus == NULL) || (ch->enabled == 0U)) {
            continue;
        }
        if (hal_can_stop(ch->bus) != HAL_OK) {
            ret = HAL_ERR_HARDWARE;
        }
    }
    return ret;
}

/**
 * @brief 控制器实例号 → hal_reset 模块号
 * @param [in] inst 硬件实例号(@ref hal_obj_t.instance, 由各适配层实例定义时填)
 * @return 对应模块号; 未知实例返回 @ref HAL_RESET_MOD_NUM(越界值, 调用方按失败处理)
 */
static hal_reset_module_t can_reset_mod_of(uint8_t inst)
{
    hal_reset_module_t mod;

    switch (inst)
    {
    case 0U:
        mod = HAL_RESET_MOD_CAN0;
        break;
    case 1U:
        mod = HAL_RESET_MOD_CAN1;
        break;
    case 2U:
        mod = HAL_RESET_MOD_CAN2;
        break;
    case 3U:
        mod = HAL_RESET_MOD_CAN3;
        break;
    default:
        mod = HAL_RESET_MOD_NUM;    /* 越界: hal_reset_module 会以 HAL_ERR_PARAM 拒绝 */
        break;
    }
    return mod;
}

/** @brief 复位所有已初始化的 CAN 外设(见 hal_can.h 契约) */
static hal_status_t can_soft_reset_bus(hal_can_t *bus)
{
    hal_reset_module_t mod;
    hal_status_t rc;

    if (bus == NULL) { return HAL_ERR_PARAM; }
    if (bus->initialized == 0U) { return HAL_OK; }
    mod = can_reset_mod_of(bus->obj.instance);
    if (mod == HAL_RESET_MOD_NUM) { return HAL_ERR_PARAM; }
    (void)hal_can_stop(bus);            /* 尽力停；失败由随后的模块复位兜底 */
    rc = hal_reset_module(mod);
    /* A reset attempt makes the hardware state uncertain even on failure. */
    bus->initialized = 0U;
    bus->started = 0U;
    return rc;
}

hal_status_t hal_can_soft_reset_ch(uint8_t idx)
{
    if (idx >= CFG_CAN_COUNT) { return HAL_ERR_PARAM; }
    return can_soft_reset_bus(cfg_can_channels[idx].bus);
}

hal_status_t hal_can_soft_reset_all(void)
{
    uint8_t i;
    hal_status_t ret = HAL_OK;
    for (i = 0U; i < CFG_CAN_COUNT; i++) {
        hal_can_t *bus = cfg_can_channels[i].bus;
        if ((bus != NULL) && (can_soft_reset_bus(bus) != HAL_OK)) {
            ret = HAL_ERR_HARDWARE;
        }
    }
    return ret;
}

/**
 * @brief 启动指定通道(仅 MCU 侧)
 * @param idx 通道下标(0~CFG_CAN_COUNT-1)
 * @details 未初始化过的通道会先注入 mb_cfg 并 init, 再 start(可重复调用)。
 * @retval HAL_OK / @ref HAL_ERR_PARAM 下标越界或该通道无 bus / 来自 init/start 的错误码
 */
hal_status_t hal_can_start_ch(uint8_t idx)
{
    const cfg_can_channel_t *ch;

    if (idx >= CFG_CAN_COUNT) {
        return HAL_ERR_PARAM;
    }
    ch = &cfg_can_channels[idx];
    if (ch->bus == NULL) {
        return HAL_ERR_PARAM;
    }
    if (ch->bus->initialized == 0U) {
        ch->bus->mb_cfg = ch->mb;
        if (hal_can_init(ch->bus) != HAL_OK) {
            return HAL_ERR_HARDWARE;
        }
    }
    return hal_can_start(ch->bus);
}

/**
 * @brief 停止指定通道(仅 MCU 侧)
 * @param idx 通道下标(0~CFG_CAN_COUNT-1)
 * @retval HAL_OK / @ref HAL_ERR_PARAM / 来自 stop 的错误码
 */
hal_status_t hal_can_stop_ch(uint8_t idx)
{
    if (idx >= CFG_CAN_COUNT) {
        return HAL_ERR_PARAM;
    }
    if (cfg_can_channels[idx].bus == NULL) {
        return HAL_ERR_PARAM;
    }
    return hal_can_stop(cfg_can_channels[idx].bus);
}

/**
 * @brief 设置指定通道的 listen-only 模式（只收不发）
 * @param idx 通道下标(0~CFG_CAN_COUNT-1)
 * @param enable 真为只收不发；假为恢复正常收发
 * @retval HAL_OK 已写入并回读复核
 * @retval @ref HAL_ERR_PARAM 下标越界或该通道无 bus
 * @retval @ref HAL_ERR_NOT_READY 该通道尚未初始化
 * @retval @ref HAL_ERR_TIMEOUT 冻结/解冻未在预算内确认，硬件状态未知
 * @note 不自动初始化：模式位是运行期属性，在没 init 的通道上写它只会得到 一个语义不明的控制器。需要自动 init 的场景请先调 @ref hal_can_start_ch。
 */
hal_status_t hal_can_set_listen_only_ch(uint8_t idx, bool enable)
{
    const cfg_can_channel_t *ch;

    if (idx >= CFG_CAN_COUNT) {
        return HAL_ERR_PARAM;
    }
    ch = &cfg_can_channels[idx];
    if (ch->bus == NULL) {
        return HAL_ERR_PARAM;
    }
    if (ch->bus->initialized == 0U) {
        return HAL_ERR_NOT_READY;
    }
    return hal_can_set_listen_only(ch->bus, enable);
}

/**
 * @brief 主循环: 遍历所有通道的 bus 调 poll(分发接收帧到已注册回调)
 * @note 空队列/未启动的 bus 调用 poll 安全(仅空转)。
 */
void hal_can_poll_all(void)
{
    uint8_t i;

    for (i = 0U; i < CFG_CAN_COUNT; i++) {
        hal_can_t *bus = cfg_can_channels[i].bus;
        if (bus != NULL) {
            hal_can_poll(bus);
        }
    }
}

/**
 * @brief 按通道下标发一帧
 * @param idx 通道下标
 * @param frame 待发帧(不得为 NULL)
 * @retval HAL_OK / @ref HAL_ERR_PARAM / 来自 hal_can_send 的错误码
 */
hal_status_t hal_can_send_ch(uint8_t idx, const hal_can_frame_t *frame)
{
    if ((idx >= CFG_CAN_COUNT) || (frame == NULL)) {
        return HAL_ERR_PARAM;
    }
    if (cfg_can_channels[idx].bus == NULL) {
        return HAL_ERR_PARAM;
    }
    return hal_can_send(cfg_can_channels[idx].bus, frame);
}

/* 发送确认回调：唯一存放点 + 分发 */

/**
 * @brief 已注册的确认回调（NULL = 未注册，确认丢弃）
 * @note 只在初始化序列里由 @ref hal_can_set_tx_confirm 写一次；之后只读。 运行期不提供替换/注销，故无需临界区（写发生在 start 之前）。
 */
static hal_can_tx_confirm_t s_tx_confirm;

/** @brief 注册发送确认回调（见 `hal_can.h` 的同名声明） */
hal_status_t hal_can_set_tx_confirm(hal_can_tx_confirm_t callback)
{
    if (callback == NULL) {
        return HAL_ERR_PARAM;
    }
    if (s_tx_confirm == callback) {
        return HAL_OK;          /* 幂等：同一回调重入不算错 */
    }
    if (s_tx_confirm != NULL) {
        return HAL_ERR_BUSY;    /* 已有另一个所有者：拒绝静默替换，见头文件 */
    }
    s_tx_confirm = callback;
    return HAL_OK;
}

/** @brief 分发一次发送确认（内部接缝，见 `hal_can_priv.h`） */
void hal_can_dispatch_tx_confirm(uint8_t controller, uint32_t can_id,
                                 uint32_t req_token, hal_status_t result)
{
    if (s_tx_confirm != NULL) {
        s_tx_confirm(controller, can_id, req_token, result);
    }
}

/**
 * @brief 取指定通道的 bus 实例
 * @param idx 通道下标
 * @return bus 指针; 越界或未配置返回 NULL
 * @note 供 cmd/诊断层遍历用, 避免上层 include cfg_can.h。
 */
hal_can_t *hal_can_get_ch(uint8_t idx)
{
    if (idx >= CFG_CAN_COUNT) {
        return NULL;
    }
    return cfg_can_channels[idx].bus;
}

/**
 * @brief 取指定通道名(cfg 表中的板级网络名)
 * @param idx 通道下标
 * @return 通道名; 越界或未命名返回 "?"
 */
const char *hal_can_get_ch_name(uint8_t idx)
{
    if ((idx >= CFG_CAN_COUNT) || (cfg_can_channels[idx].name == NULL)) {
        return "?";
    }
    return cfg_can_channels[idx].name;
}

/** @brief 取板级通道总数 */
uint8_t hal_can_get_ch_count(void)
{
    return (uint8_t)CFG_CAN_COUNT;
}

/**
 * @brief 取指定通道的 MB/波特率配置(只读)
 * @param idx 通道下标
 * @return 配置指针; 越界或未配置返回 NULL(表示走适配层默认)
 */
const hal_can_mb_cfg_t *hal_can_get_ch_mb(uint8_t idx)
{
    if (idx >= CFG_CAN_COUNT) {
        return NULL;
    }
    return cfg_can_channels[idx].mb;
}
