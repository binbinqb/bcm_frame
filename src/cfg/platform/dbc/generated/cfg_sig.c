/**
 * @file cfg_sig.c
 * @brief Signal Binding 静态表（生成物，勿手改）
 *
 * @details 由 scripts/gen_signals.py 生成。位布局在本文件里**只以函数指针形式**出现
 *          （指向 codec 的 pack/unpack），没有任何位偏移常量。
 *
 * @author  binbina
 *
 * @ingroup cfg_sig
 */

#include <stddef.h>   /* NULL —— 表里无枚举时用 */

#include "cfg_sig.h"
#include "sig_codec.h"   /* codec 适配器声明（实现在 bsw，本文件只引用） */

/* ── 类型化初值对象：矩阵初值（台架无矩阵时全 0）── */
/* ⚠ codec 的 _init() 只做 memset(0)，不能用它代替本对象（T12 评审 P0-2） */
static const struct bench_codec_bench_status_t s_initial_0 = {
    .sig_le_u8 = 5,   /* SigLeU8 */
    .sig_le_enum = 0,   /* SigLeEnum */
    .sig_be_u16 = 4660,   /* SigBeU16 */
    .sig_le_s12 = -100,   /* SigLeS12 */
    .sig_be_s16 = 0,   /* SigBeS16 */
};

static const struct bench_codec_bench_cmd_t s_initial_1 = {
    .cmd_u8 = 0,   /* CmdU8 */
    .cmd_s16 = 0,   /* CmdS16 */
    .cmd_scaled = 20,   /* CmdScaled */
    .cmd_enum = 0,   /* CmdEnum */
};

/* ── 枚举表（DBC VAL_ 原文，逐信号、零全局假设）── */
static const cfg_sig_choice_t s_ch_1[] = {
    { .raw = 0, .name = "Off" },
    { .raw = 1, .name = "On" },
    { .raw = 2, .name = "Error" },
    { .raw = 3, .name = "Invalid" },
};

static const cfg_sig_choice_t s_ch_8[] = {
    { .raw = 0, .name = "Idle" },
    { .raw = 1, .name = "Start" },
    { .raw = 2, .name = "Stop" },
    { .raw = 3, .name = "Reset" },
};

/* ── 语义表（无位字段）── */
static const sig_semantic_t s_sem[] = {
    /* 0: BENCH_STATUS.SigLeU8 */
    {
        .name         = "SigLeU8",
        .initial      = 5,
        .invalid      = 0,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = NULL,
        .choice_num   = 0U,
        .flags        = 0x01U,
    },
    /* 1: BENCH_STATUS.SigLeEnum */
    {
        .name         = "SigLeEnum",
        .initial      = 0,
        .invalid      = 3,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = s_ch_1,
        .choice_num   = 4U,
        .flags        = 0x02U,
    },
    /* 2: BENCH_STATUS.SigBeU16 */
    {
        .name         = "SigBeU16",
        .initial      = 4660,
        .invalid      = 0,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = NULL,
        .choice_num   = 0U,
        .flags        = 0x01U,
    },
    /* 3: BENCH_STATUS.SigLeS12 */
    {
        .name         = "SigLeS12",
        .initial      = -100,
        .invalid      = 0,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = NULL,
        .choice_num   = 0U,
        .flags        = 0x01U,
    },
    /* 4: BENCH_STATUS.SigBeS16 */
    {
        .name         = "SigBeS16",
        .initial      = 0,
        .invalid      = 0,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = NULL,
        .choice_num   = 0U,
        .flags        = 0x00U,
    },
    /* 5: BENCH_CMD.CmdU8 */
    {
        .name         = "CmdU8",
        .initial      = 0,
        .invalid      = 0,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = NULL,
        .choice_num   = 0U,
        .flags        = 0x00U,
    },
    /* 6: BENCH_CMD.CmdS16 */
    {
        .name         = "CmdS16",
        .initial      = 0,
        .invalid      = 0,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = NULL,
        .choice_num   = 0U,
        .flags        = 0x00U,
    },
    /* 7: BENCH_CMD.CmdScaled */
    {
        .name         = "CmdScaled",
        .initial      = 20,
        .invalid      = 0,
        .scale_num    = 1,
        .scale_den    = 2,
        .offset_milli = -10000,
        .choices      = NULL,
        .choice_num   = 0U,
        .flags        = 0x01U,
    },
    /* 8: BENCH_CMD.CmdEnum */
    {
        .name         = "CmdEnum",
        .initial      = 0,
        .invalid      = 3,
        .scale_num    = 1,
        .scale_den    = 1,
        .offset_milli = 0,
        .choices      = s_ch_8,
        .choice_num   = 4U,
        .flags        = 0x02U,
    },
};

/* ── 布局表 ── */
static const sig_layout_t s_layout[] = {
    {
        .name        = "BENCH_STATUS",
        .unpack      = sig_codec_unpack_0,
        .pack        = sig_codec_pack_0,
        .init        = sig_codec_init_0,
        .validate    = sig_codec_validate_0,
        .initial     = &s_initial_0,
        .struct_size = (uint16_t)sizeof(struct bench_codec_bench_status_t),
        .first_sig   = 0U,
        .sig_num     = 5U,
        .frame_len   = (uint8_t)8U,   /* BENCH_CODEC_BENCH_STATUS_LENGTH */
    },
    {
        .name        = "BENCH_CMD",
        .unpack      = sig_codec_unpack_1,
        .pack        = sig_codec_pack_1,
        .init        = sig_codec_init_1,
        .validate    = sig_codec_validate_1,
        .initial     = &s_initial_1,
        .struct_size = (uint16_t)sizeof(struct bench_codec_bench_cmd_t),
        .first_sig   = 5U,
        .sig_num     = 4U,
        .frame_len   = (uint8_t)8U,   /* BENCH_CODEC_BENCH_CMD_LENGTH */
    },
};

/* ── 绑定表（方向 + I-PDU；同布局可多实例）── */
static const sig_binding_t s_binding[] = {
    { .name = "BENCH_STATUS_rx", .layout = 0U, .dir = SIG_DIR_RX, .pdu = 0x0100U },
    { .name = "BENCH_CMD_tx", .layout = 1U, .dir = SIG_DIR_TX, .pdu = 0x0201U },
    { .name = "BENCH_CMD_rx", .layout = 1U, .dir = SIG_DIR_RX, .pdu = 0x0101U },
};

const sig_layout_t *cfg_sig_layout(uint16_t *num)
{
    if (num != NULL) {
        *num = (uint16_t)(sizeof(s_layout) / sizeof(s_layout[0]));
    }
    return s_layout;
}

const sig_binding_t *cfg_sig_binding(uint16_t *num)
{
    if (num != NULL) {
        *num = (uint16_t)(sizeof(s_binding) / sizeof(s_binding[0]));
    }
    return s_binding;
}

const sig_semantic_t *cfg_sig_semantic(uint16_t *num)
{
    if (num != NULL) {
        *num = (uint16_t)(sizeof(s_sem) / sizeof(s_sem[0]));
    }
    return s_sem;
}
