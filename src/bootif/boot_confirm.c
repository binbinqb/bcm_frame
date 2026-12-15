/**
 * @file    boot_confirm.c
 * @brief   App 侧自动确认实现（读 Meta → 计时 → 写 CONFIRMED）。
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|首版：5 s 自动确认|
 */

#include "boot_confirm.h"

#include "boot_layout.h"
#include "boot_meta.h"

#include "boot_slot.h"               /* BootSlot_Current —— 本槽号（唯一读 VTOR 处） */
#include "hal_dflash.h"
#include "hal_systick.h"

#if defined(CONFIG_CAN)
#include "hal_can.h"
#endif
#if defined(CONFIG_CANIF)
#include "canif.h"
#endif
#if defined(CONFIG_IOHWAB)
#include "iohwab.h"
#endif

/** @brief Meta 的 DFlash 接缝（与 Boot 同一套实现，就地重复两份是刻意的：
 *         它只是三个 hal_dflash 的薄转发，抽公共层反而让依赖方向变复杂）。 */
static bool confirm_io_read(uint32_t addr, void *dst, uint32_t len)
{
    return hal_dflash_read(addr, (uint8_t *)dst, len) == HAL_OK;
}

static bool confirm_io_erase(uint32_t addr)
{
    return hal_dflash_erase(addr) == HAL_OK;
}

static bool confirm_io_program(uint32_t addr, const uint8_t *src, uint32_t len)
{
    return hal_dflash_program(addr, src, len) == HAL_OK;
}

static const boot_meta_io_t s_io = {
    .read = confirm_io_read,
    .erase = confirm_io_erase,
    .program = confirm_io_program,
    .copy_addr = { BOOTIF_PARAM_A_ADDR, BOOTIF_PARAM_B_ADDR }
};

static bool s_pending;          /**< 本槽待确认。 */
static uint32_t s_start_ms;     /**< 计时起点。 */

void BootConfirm_Init(void)
{
    boot_meta_t meta;
    uint8_t slot;
    uint8_t state;

    s_pending = false;

    /* 槽号由 VTOR 反推（见 boot_slot.h）：比任何传参都可靠。 */
    slot = BootSlot_Current();

    if (!boot_meta_load(&meta, &s_io))
    {
        return;                     /* Meta 无效：没有"待确认"这回事 */
    }
    state = meta.slot[slot].state;
    if (state == (uint8_t)BOOT_META_STATE_PENDING)
    {
        s_pending = true;
        s_start_ms = hal_systick_ms();
    }
}

/**
 * @brief CAN 是否"真的活着"：所有已初始化的控制器都处于 ACTIVE，且至少有一帧
 *        被总线 ACK 过。
 * @details 只查 `is_initialized` 不够——控制器初始化为 ACTIVE 但收发器没使能、
 *          或总线没接，照样"初始化成功"。`tx_confirmed` 是唯一能证明"帧真的上过
 *          总线并被人 ACK"的计数。
 * @note    没有 CAN 的工程（若将来有）不因此卡住确认。
 */
static bool health_can(void)
{
#if defined(CONFIG_CAN)
    bool any = false;

#if defined(CONFIG_CAN_0)
    if (hal_can_is_initialized(&hal_can0))
    {
        any = true;
        if (hal_can_get_error_state(&hal_can0) != HAL_CAN_ERRORSTATE_ACTIVE)
        {
            return false;
        }
    }
#endif
#if defined(CONFIG_CAN_1)
    if (hal_can_is_initialized(&hal_can1))
    {
        any = true;
        if (hal_can_get_error_state(&hal_can1) != HAL_CAN_ERRORSTATE_ACTIVE)
        {
            return false;
        }
    }
#endif
    if (!any)
    {
        return false;              /* 配置了 CAN 却一个都没起来 */
    }

#if defined(CONFIG_CANIF)
    {
        canif_stats_t st;

        CanIf_GetStats(&st);
        if (st.tx_confirmed == 0U)
        {
            return false;          /* 一帧都没 ACK 过：还不能证明链路可用 */
        }
        if (st.tx_id_mismatch != 0U)
        {
            return false;          /* 串号/配置漂移：宁可回退也不确认 */
        }
    }
#endif
    return true;
#else
    return true;
#endif
}

/**
 * @brief 输出子系统是否"真的在驱动"：写过引脚且没有写失败。
 * @note  当前板级没有逐路输出回读通道，这里是**代理判据**：`write_err == 0`
 *        说明平台写接口没报错、`writes > 0` 说明真的落到了引脚（不是被闭锁
 *        或值未变短路掉的假象）。等回读器件到位后在本函数内换成逐路比对，
 *        调用方不变。
 */
static bool health_out(void)
{
#if defined(CONFIG_IOHWAB)
    iohwab_stats_t st;

    IoHwAb_GetStats(&st);
    return (st.write_err == 0U) && (st.writes > 0U);
#else
    return true;
#endif
}

void BootConfirm_Poll(void)
{
    boot_meta_t meta;
    boot_meta_t out;
    uint8_t slot;

    if (!s_pending)
    {
        return;
    }
    if ((hal_systick_ms() - s_start_ms) < BOOT_CONFIRM_DELAY_MS)
    {
        return;
    }

    /* 时间到 ≠ 健康。定案 §5.3 要求"能证明它在正常工作"才确认：
     * CAN 必须 ACTIVE 且有被 ACK 的帧，输出必须真的写过引脚且无写错。
     * 判据不满足就继续等（不重置计时）——如果一直不满足，试运行预算会耗尽，
     * Boot 会按 BAD 回退，这正是我们想要的结果。 */
    if (!health_can() || !health_out())
    {
        return;
    }

    /* 到点：重新读一次 Meta（Boot 可能在此期间改过它），确认本槽仍是 PENDING
     * 再写 CONFIRMED——否则会把"已被判 BAD / 已切走"的槽又救回来。 */
    if (!boot_meta_load(&meta, &s_io))
    {
        s_pending = false;
        return;
    }
    slot = BootSlot_Current();
    if (meta.slot[slot].state != (uint8_t)BOOT_META_STATE_PENDING)
    {
        s_pending = false;
        return;
    }

    if (boot_meta_set_slot_state(&meta, slot, BOOT_META_STATE_CONFIRMED,
                                 meta.slot[slot].image_len, meta.slot[slot].image_crc,
                                 &s_io, &out))
    {
        s_pending = false;          /* 确认成功：试运行结束，预算清零 */
    }
    else
    {
        /* 写失败：下一拍再试（不放弃——掉电/擦写失败是暂时的）。 */
        s_start_ms = hal_systick_ms();
    }
}

bool BootConfirm_Pending(void)
{
    return s_pending;
}

bool BootConfirm_Force(void)
{
    boot_meta_t meta;
    boot_meta_t out;
    uint8_t slot;

    if (!boot_meta_load(&meta, &s_io))
    {
        return false;
    }
    slot = BootSlot_Current();
    if (meta.slot[slot].state != (uint8_t)BOOT_META_STATE_PENDING)
    {
        return false;                   /* 已是 CONFIRMED/BAD/EMPTY：无事可做 */
    }
    if (!boot_meta_set_slot_state(&meta, slot, BOOT_META_STATE_CONFIRMED,
                                  meta.slot[slot].image_len, meta.slot[slot].image_crc,
                                  &s_io, &out))
    {
        return false;
    }
    s_pending = false;
    return true;
}
