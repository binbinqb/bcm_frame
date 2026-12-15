/**
 * @file    boot_select.c
 * @brief   启动决策的实现：候选裁决顺序见 boot_select.h，此处不赘述。
 * @details 实现侧只需保证两件事与文档逐字一致：
 *          1. **PENDING 的试运行预算先落盘、后开跑**——bump 失败立即放弃该槽；
 *          2. **一切"判坏"都只降级内存视图 + 尽力持久化**——持久化失败不改变
 *             本次决策，只意味着下次复位还会重判一遍。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P0 首版|
 *
 * @author  binbina
 * @version 1.0.0
 */

#include "boot_select.h"

/* ================================================================
 * 1 内部辅助
 * ================================================================ */

/** @brief 槽是否"可跑"：头与全量 CRC 都要过。 */
static bool slot_bootable(const boot_slot_view_t *view)
{
    return view->hdr_valid && view->img_crc_valid;
}

/**
 * @brief 启动前把槽降级为不可跑，并按需持久化判 BAD。
 * @return true 视图仍不可跑（恒为 false 的语义占位由调用方逻辑保证）。
 * @note  头都没过 ⇒ 按 EMPTY 处理，不写闪存（镜像可能只是空的）；
 *        头过了 CRC 没过 ⇒ 内容坏了，标 BAD（写失败不影响本次决策）。
 */
static void demote_slot(const boot_meta_t *meta, uint8_t slot,
                        const boot_slot_view_t *view, const boot_meta_io_t *io)
{
    if (meta->slot[slot].state == (uint8_t)BOOT_META_STATE_EMPTY)
    {
        return;                                   /* EMPTY 无账可降 */
    }
    if (!view->hdr_valid)
    {
        return;                                   /* 头失败只降级内存视图，不写闪存 */
    }
    /* 头过、CRC 不过：内容损坏，判 BAD。持久化失败也照判——
     * 本次决策用的是内存视图，落盘只影响下次复位是否重判。 */
    (void)boot_meta_set_slot_state(meta, slot, BOOT_META_STATE_BAD, 0UL, 0UL, io, NULL);
}

/**
 * @brief 在两槽中找"CONFIRMED 且可跑"的槽；preferred 作提示优先。
 * @return 找到返回槽号；找不到返回 0xFF。
 */
static uint8_t pick_confirmed(const boot_meta_t *meta, const boot_slot_view_t view[])
{
    uint8_t order[2];
    uint8_t i;

    order[0U] = meta->preferred;                  /* preferred 只是提示，先试它 */
    order[1U] = (uint8_t)(meta->preferred ^ 1U);
    if (meta->preferred >= BOOT_META_SLOT_COUNT)
    {
        order[0U] = 0U;                           /* 提示越界按无提示处理 */
        order[1U] = 1U;
    }
    for (i = 0U; i < BOOT_META_SLOT_COUNT; i++)
    {
        uint8_t s = order[i];

        if ((meta->slot[s].state == (uint8_t)BOOT_META_STATE_CONFIRMED) &&
            slot_bootable(&view[s]))
        {
            return s;
        }
    }
    return 0xFFU;
}

/* ================================================================
 * 2 决策入口
 * ================================================================ */

boot_select_outcome_t boot_select_run(const boot_meta_t *meta, bool meta_valid,
                                      const boot_slot_view_t view[],
                                      const boot_meta_io_t *io,
                                      uint8_t *chosen_slot)
{
    boot_meta_t working;
    uint8_t i;

    if (!meta_valid)
    {
        return BOOT_SELECT_STAY;                  /* 无 Meta：等刷写，不猜 */
    }

    working = *meta;

    /* 第 2 步：逐槽降级（头失败按 EMPTY；CRC 失败判 BAD）。 */
    for (i = 0U; i < BOOT_META_SLOT_COUNT; i++)
    {
        if (!slot_bootable(&view[i]))
        {
            demote_slot(&working, i, &view[i], io);
            working.slot[i].state = (uint8_t)BOOT_META_STATE_EMPTY;
        }
    }

    /* 第 3(a/4) 步：PENDING 候选——预算先落盘，后开跑。 */
    for (i = 0U; i < BOOT_META_SLOT_COUNT; i++)
    {
        if ((working.slot[i].state == (uint8_t)BOOT_META_STATE_PENDING) &&
            (working.slot[i].attempts < BOOT_SELECT_MAX_ATTEMPTS) &&
            slot_bootable(&view[i]))
        {
            boot_meta_t after;

            if (boot_meta_bump_attempts(&working, i, io, &after))
            {
                if (chosen_slot != NULL)
                {
                    *chosen_slot = i;
                }
                return BOOT_SELECT_RUN;
            }
            /* attempts 写失败 ⇒ 该 PENDING 禁止启动（定案 §4.5）。
             * 内存视图降级为 EMPTY，落回 CONFIRMED 路径。 */
            working.slot[i].state = (uint8_t)BOOT_META_STATE_EMPTY;
            break;                                /* 按文档只回退 CONFIRMED，不试另一个 PENDING */
        }
        if ((working.slot[i].state == (uint8_t)BOOT_META_STATE_PENDING) &&
            (working.slot[i].attempts >= BOOT_SELECT_MAX_ATTEMPTS))
        {
            /* 第 3(b) 步：预算耗尽 ⇒ 内存判 BAD 并尝试持久化。 */
            (void)boot_meta_set_slot_state(&working, i, BOOT_META_STATE_BAD,
                                           0UL, 0UL, io, NULL);
            working.slot[i].state = (uint8_t)BOOT_META_STATE_EMPTY;
        }
    }

    /* 第 3(c/d) 步：CONFIRMED 候选。 */
    {
        uint8_t confirmed = pick_confirmed(&working, view);

        if (confirmed != 0xFFU)
        {
            if (chosen_slot != NULL)
            {
                *chosen_slot = confirmed;
            }
            return BOOT_SELECT_RUN;
        }
    }

    return BOOT_SELECT_STAY;                      /* 第 3(e) 步 */
}
