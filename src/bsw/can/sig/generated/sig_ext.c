/**
 * @file sig_ext.c
 * @brief Signal Binding 类型化包装与字段访问表（生成物，勿手改）
 *
 * @details rx_read：读 Com 快照 → 首帧前用初值 → 解包 → 质量映射。
 *          tx_write：字段范围校验 → pack → Com_UpdateTx（不触发发送）。
 *          tx_request：仅事件型可请求（周期型由 Com 节拍发送）。
 *
 * @author  binbina
 *
 * @ingroup bsw_sig
 */

#include <stddef.h>   /* NULL */

#include "sig_ext.h"

/* ── codec 适配器（cfg 的 layout 表引用这里的符号）── */
int sig_codec_unpack_0(void *dst, const uint8_t *data, size_t len)
{
    return bench_codec_bench_status_unpack((struct bench_codec_bench_status_t *)dst, data, len);
}

int sig_codec_pack_0(uint8_t *data, size_t len, const void *src)
{
    return bench_codec_bench_status_pack(data, (const struct bench_codec_bench_status_t *)src, len);
}

void sig_codec_init_0(void *dst)
{
    (void)bench_codec_bench_status_init((struct bench_codec_bench_status_t *)dst);
}

int sig_codec_unpack_1(void *dst, const uint8_t *data, size_t len)
{
    return bench_codec_bench_cmd_unpack((struct bench_codec_bench_cmd_t *)dst, data, len);
}

int sig_codec_pack_1(uint8_t *data, size_t len, const void *src)
{
    return bench_codec_bench_cmd_pack(data, (const struct bench_codec_bench_cmd_t *)src, len);
}

void sig_codec_init_1(void *dst)
{
    (void)bench_codec_bench_cmd_init((struct bench_codec_bench_cmd_t *)dst);
}

/* ── 字段访问表：每个信号一对 get/set，set 带原始位宽边界 ── */
static int32_t s_bench_status_get_0(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_status_t *)frame)->sig_le_u8);
}

static bool s_bench_status_set_0(void *frame, int32_t raw)
{
    if ((raw < 0) || (raw > 255)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_status_t *)frame)->sig_le_u8 = (uint8_t)raw;
    return true;
}

static int32_t s_bench_status_get_1(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_status_t *)frame)->sig_le_enum);
}

static bool s_bench_status_set_1(void *frame, int32_t raw)
{
    if ((raw < 0) || (raw > 15)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_status_t *)frame)->sig_le_enum = (uint8_t)raw;
    return true;
}

static int32_t s_bench_status_get_2(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_status_t *)frame)->sig_be_u16);
}

static bool s_bench_status_set_2(void *frame, int32_t raw)
{
    if ((raw < 0) || (raw > 65535)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_status_t *)frame)->sig_be_u16 = (uint16_t)raw;
    return true;
}

static int32_t s_bench_status_get_3(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_status_t *)frame)->sig_le_s12);
}

static bool s_bench_status_set_3(void *frame, int32_t raw)
{
    if ((raw < -2048) || (raw > 2047)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_status_t *)frame)->sig_le_s12 = (int16_t)raw;
    return true;
}

static int32_t s_bench_status_get_4(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_status_t *)frame)->sig_be_s16);
}

static bool s_bench_status_set_4(void *frame, int32_t raw)
{
    if ((raw < -32768) || (raw > 32767)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_status_t *)frame)->sig_be_s16 = (int16_t)raw;
    return true;
}

static const sig_field_acc_t s_bench_status_acc[] = {
    { s_bench_status_get_0, s_bench_status_set_0 },   /* SigLeU8 */
    { s_bench_status_get_1, s_bench_status_set_1 },   /* SigLeEnum */
    { s_bench_status_get_2, s_bench_status_set_2 },   /* SigBeU16 */
    { s_bench_status_get_3, s_bench_status_set_3 },   /* SigLeS12 */
    { s_bench_status_get_4, s_bench_status_set_4 },   /* SigBeS16 */
};

const sig_field_acc_t *sig_bench_status_acc(void)
{
    return s_bench_status_acc;
}

static int32_t s_bench_cmd_get_0(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_cmd_t *)frame)->cmd_u8);
}

static bool s_bench_cmd_set_0(void *frame, int32_t raw)
{
    if ((raw < 0) || (raw > 255)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_cmd_t *)frame)->cmd_u8 = (uint8_t)raw;
    return true;
}

static int32_t s_bench_cmd_get_1(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_cmd_t *)frame)->cmd_s16);
}

static bool s_bench_cmd_set_1(void *frame, int32_t raw)
{
    if ((raw < -32768) || (raw > 32767)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_cmd_t *)frame)->cmd_s16 = (int16_t)raw;
    return true;
}

static int32_t s_bench_cmd_get_2(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_cmd_t *)frame)->cmd_scaled);
}

static bool s_bench_cmd_set_2(void *frame, int32_t raw)
{
    if ((raw < 0) || (raw > 255)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_cmd_t *)frame)->cmd_scaled = (uint8_t)raw;
    return true;
}

static int32_t s_bench_cmd_get_3(const void *frame)
{
    return (int32_t)(((const struct bench_codec_bench_cmd_t *)frame)->cmd_enum);
}

static bool s_bench_cmd_set_3(void *frame, int32_t raw)
{
    if ((raw < 0) || (raw > 15)) {
        return false;   /* 越界拒绝，不截断 */
    }
    ((struct bench_codec_bench_cmd_t *)frame)->cmd_enum = (uint8_t)raw;
    return true;
}

static const sig_field_acc_t s_bench_cmd_acc[] = {
    { s_bench_cmd_get_0, s_bench_cmd_set_0 },   /* CmdU8 */
    { s_bench_cmd_get_1, s_bench_cmd_set_1 },   /* CmdS16 */
    { s_bench_cmd_get_2, s_bench_cmd_set_2 },   /* CmdScaled */
    { s_bench_cmd_get_3, s_bench_cmd_set_3 },   /* CmdEnum */
};

const sig_field_acc_t *sig_bench_cmd_acc(void)
{
    return s_bench_cmd_acc;
}

/* ── 字段访问表分发（按布局下标）── */
static const sig_field_acc_t *const s_acc_tab[] = {
    s_bench_status_acc,
    s_bench_cmd_acc,
};

const sig_field_acc_t *sig_acc(uint8_t layout)
{
    if (layout >= (uint8_t)(sizeof(s_acc_tab) / sizeof(s_acc_tab[0]))) {
        return NULL;
    }
    return s_acc_tab[layout];
}

/* ── 字段范围校验（TX 用）：越界整帧拒绝，codec 的 pack 会静默掩码 ── */
static bool s_bench_status_in_range(const struct bench_codec_bench_status_t *v)
{
    return bench_codec_bench_status_sig_le_u8_is_in_range(v->sig_le_u8)
        && bench_codec_bench_status_sig_le_enum_is_in_range(v->sig_le_enum)
        && ((v->sig_le_enum == 0) || (v->sig_le_enum == 1) || (v->sig_le_enum == 2) || (v->sig_le_enum == 3))
        && bench_codec_bench_status_sig_be_u16_is_in_range(v->sig_be_u16)
        && bench_codec_bench_status_sig_le_s12_is_in_range(v->sig_le_s12)
        && bench_codec_bench_status_sig_be_s16_is_in_range(v->sig_be_s16);
}

static bool s_bench_cmd_in_range(const struct bench_codec_bench_cmd_t *v)
{
    return bench_codec_bench_cmd_cmd_u8_is_in_range(v->cmd_u8)
        && bench_codec_bench_cmd_cmd_s16_is_in_range(v->cmd_s16)
        && bench_codec_bench_cmd_cmd_scaled_is_in_range(v->cmd_scaled)
        && bench_codec_bench_cmd_cmd_enum_is_in_range(v->cmd_enum)
        && ((v->cmd_enum == 0) || (v->cmd_enum == 1) || (v->cmd_enum == 2) || (v->cmd_enum == 3));
}

/* ── validate 适配器（layout.validate 指向这里；通用 TX 入口用它）── */
bool sig_codec_validate_0(const void *frame)
{
    return s_bench_status_in_range((const struct bench_codec_bench_status_t *)frame);
}

bool sig_codec_validate_1(const void *frame)
{
    return s_bench_cmd_in_range((const struct bench_codec_bench_cmd_t *)frame);
}

/* ── 类型化包装 ── */
hal_status_t sig_bench_status_rx_read(struct bench_codec_bench_status_t *out, sig_info_t *info)
{
    return Sig_RxRead(CFG_SIG_BIND_BENCH_STATUS_RX, out, info);
}

hal_status_t sig_bench_cmd_tx_write(const struct bench_codec_bench_cmd_t *in)
{
    if ((in == NULL) || (!s_bench_cmd_in_range(in))) {
        return HAL_ERR_PARAM;   /* 越界整帧拒绝：不写缓冲、不截断 */
    }
    return Sig_TxWrite(CFG_SIG_BIND_BENCH_CMD_TX, in);
}

hal_status_t sig_bench_cmd_tx_request(void)
{
    return Sig_TxRequest(CFG_SIG_BIND_BENCH_CMD_TX);
}

hal_status_t sig_bench_cmd_rx_read(struct bench_codec_bench_cmd_t *out, sig_info_t *info)
{
    return Sig_RxRead(CFG_SIG_BIND_BENCH_CMD_RX, out, info);
}
