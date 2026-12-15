/**
 * @file    boot_state.c
 * @brief   Boot 运行期状态实现。
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2b 首版|
 */

#include "boot_state.h"

#include "boot_layout.h"

/** @brief Meta 快照（Boot 运行期只读；改 Meta 走 boot_meta_commit）。 */
static boot_meta_t s_meta;

/** @brief 快照是否有效。 */
static bool s_valid;

/** @brief Flash 接缝。 */
static const boot_meta_io_t *s_io;

void BootState_Init(const boot_meta_t *meta, bool valid, const boot_meta_io_t *io)
{
    s_io = io;
    s_valid = (meta != NULL) && valid;

    if (s_valid)
    {
        s_meta = *meta;
    }
    else
    {
        /* 出厂默认：A 活动、A CONFIRMED、B EMPTY（与定案 §4.2 的回落一致）。
         * 只存在于 RAM，首次提交才落盘。 */
        uint32_t i;

        for (i = 0U; i < sizeof(boot_meta_t); i++)
        {
            ((uint8_t *)&s_meta)[i] = 0U;
        }
        s_meta.slot[0].state = (uint8_t)BOOT_META_STATE_CONFIRMED;
        s_meta.slot[1].state = (uint8_t)BOOT_META_STATE_EMPTY;
        s_meta.preferred = 0U;
    }
}

uint8_t BootState_Active(void)
{
    uint8_t active;

    if (!s_valid)
    {
        return 0U;
    }
    active = (uint8_t)((s_meta.preferred < 2U) ? s_meta.preferred : 0U);
    return active;
}

uint8_t BootState_Target(void)
{
    return (uint8_t)(BootState_Active() ^ 1U);
}

bool BootState_Valid(void)
{
    return s_valid;
}

const boot_meta_t *BootState_Meta(void)
{
    return &s_meta;
}

const boot_meta_io_t *BootState_Io(void)
{
    return s_io;
}

bool BootState_CommitPending(uint8_t slot, uint32_t len, uint32_t crc)
{
    boot_meta_t out;

    if ((slot >= 2U) || (s_io == NULL))
    {
        return false;
    }

    /* ① 置 PENDING + 镜像摘要（confirm 语义会清 attempts，这里不是确认，走 set_slot_state） */
    if (!boot_meta_set_slot_state(&s_meta, slot, BOOT_META_STATE_PENDING, len, crc, s_io, &out))
    {
        return false;
    }
    s_meta = out;

    /* ② preferred 指向新槽（只是提示；是否真的启动仍由 boot_select 按状态判定） */
    if (!boot_meta_set_preferred(&s_meta, slot, s_io, &out))
    {
        return false;
    }
    s_meta = out;
    s_valid = true;

    return true;
}
