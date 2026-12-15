/**
 * @file    sig_cmd.c
 * @brief   Signal Binding 的 Shell 命令：`sig list` / `sig get` / `sig set` / `sig send`
 *
 * 用法：
 *   sig list                 列出所有绑定与其信号（原始值/工程量/枚举名/质量）
 *   sig get <sig_idx>        读一个信号（RX 用当前帧，TX 用影子）
 *   sig set <sig_idx> <raw>  改一个 TX 信号（整帧写回，不触发发送）
 *   sig send <binding_idx>   请求发送一个**事件型** TX 绑定（周期型会拒绝）
 *
 * @note   `sig set` 是 read-modify-write：先从影子取整帧，改一个字段，再整帧写回。
 *         否则"只设一个信号"会把同帧其他信号清零——这类错误在台架上表现为
 *         "设了 A，B 突然变成 0"，很难联想到命令面。
 * @note   `sig send` 只对事件型 PDU 有意义；周期帧由 Com 按节拍发，请求会返回
 *         HAL_ERR_PARAM（与 Com_RequestTx 的合同一致），不是缺陷。
 * @note   十进制解析手写：`strtol` 会触发半主机 `__rt_raise`（与 com_cmd 同理由）。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版（T12）：列表/读取/写入/事件请求；读取走类型化解包，写入走 read-modify-write 影子 |
 *
 * @ingroup bsw_sig
 */

#include <stdint.h>
#include <string.h>

#include "sig.h"
#include "sig_ext.h"     /* 生成物：cfg_sig.h + 类型化包装 + 字段访问表 */
#include "sh.h"

/** @brief 质量名（只给命令面） */
static const char *q_name(sig_quality_t q)
{
    if (q == SIG_FRESH) {
        return "FRESH";
    }
    if (q == SIG_STALE) {
        return "STALE";
    }
    return "NEVER";
}

/**
 * @brief 手写十进制解析（可带负号；非法/溢出返回 0）
 *
 * ★ 必须逐位判溢出：`v*10+digit` 在 int32 上会先溢出再"检查"，强转救不回来；
 *   只有负号没有数字也曾被当成 0（评审 P0-1，`sig set -` 会写索引 0）。
 */
static int parse_dec(const char *s, int32_t *out)
{
    int32_t v = 0;
    uint8_t neg = 0U;
    uint8_t digits = 0U;

    if ((s == NULL) || (out == NULL) || (*s == '\0')) {
        return 0;
    }
    if (*s == '-') {
        neg = 1U;
        s++;
    }
    while (*s != '\0') {
        int32_t d;
        if ((*s < '0') || (*s > '9')) {
            return 0;
        }
        d = (int32_t)(*s - '0');
        if (v > ((INT32_MAX - d) / 10)) {
            return 0;   /* 正数溢出；负数下界 -2147483648 由调用方的范围检查兜住 */
        }
        v = (int32_t)((v * 10) + d);
        digits = 1U;
        s++;
    }
    if (digits == 0U) {
        return 0;
    }
    *out = (neg != 0U) ? -v : v;
    return 1;
}

/** @brief 打印一个信号（会查枚举名与工程量） */
static void print_sig(uint16_t idx, int32_t raw)
{
    const sig_semantic_t *sem = NULL;
    const char *name = NULL;
    int32_t phys = 0;
    int status;

    if (Sig_Semantic(idx, &sem) != HAL_OK) {
        return;
    }
    if (Sig_PhysMilli(idx, raw, &phys) == HAL_OK) {
        status = (Sig_EnumName(idx, raw, &name) == HAL_OK) ? 1 : 0;
        if (status != 0) {
            hal_sh_print("  %2u %-16s raw=%-6d phys=%-8d %s\r\n",
                         (unsigned int)idx, sem->name, (int)raw, (int)phys, name);
        } else {
            hal_sh_print("  %2u %-16s raw=%-6d phys=%-8d\r\n",
                         (unsigned int)idx, sem->name, (int)raw, (int)phys);
        }
    }
}

/** @brief 打印一个绑定及其全部信号 */
static void print_binding(uint8_t b)
{
    uint16_t lnum = 0U;
    uint16_t bnum = 0U;
    const sig_layout_t *lay = cfg_sig_layout(&lnum);
    const sig_binding_t *bind = cfg_sig_binding(&bnum);
    cfg_sig_frame_u frame;
    sig_info_t info;
    const sig_field_acc_t *acc;
    hal_status_t rc;
    uint16_t j;

    if ((b >= bnum) || (bind[b].layout >= lnum)) {
        return;
    }
    acc = sig_acc(bind[b].layout);
    if (acc == NULL) {
        return;
    }
    (void)memset(&info, 0, sizeof(info));
    if (bind[b].dir == (uint8_t)SIG_DIR_RX) {
        rc = Sig_RxRead(b, &frame, &info);
        if (rc != HAL_OK) {
            hal_sh_print("sig[%u] %s RX pdu=0x%X 读失败 rc=%d\r\n",
                         (unsigned int)b, lay[bind[b].layout].name,
                         (unsigned int)bind[b].pdu, (int)rc);
            return;
        }
        hal_sh_print("sig[%u] %s RX pdu=0x%X q=%s seq=%u at=%u\r\n",
                     (unsigned int)b, lay[bind[b].layout].name,
                     (unsigned int)bind[b].pdu, q_name(info.quality),
                     (unsigned int)info.seq, (unsigned int)info.rx_at_ms);
    } else {
        rc = Sig_TxStaged(b, &frame);
        if (rc != HAL_OK) {
            return;
        }
        hal_sh_print("sig[%u] %s TX pdu=0x%X q=STAGED（等节拍或 sig send）\r\n",
                     (unsigned int)b, lay[bind[b].layout].name,
                     (unsigned int)bind[b].pdu);
    }
    for (j = 0U; j < lay[bind[b].layout].sig_num; j++) {
        print_sig((uint16_t)(lay[bind[b].layout].first_sig + j), acc[j].get(&frame));
    }
}

static int cmd_sig_list(void)
{
    uint16_t bnum = 0U;
    uint8_t i;

    (void)cfg_sig_binding(&bnum);
    if (bnum == 0U) {
        hal_sh_print("sig: 无绑定\r\n");
        return -1;
    }
    for (i = 0U; i < (uint8_t)bnum; i++) {
        print_binding(i);
    }
    return 0;
}

static int cmd_sig_get(const char *arg)
{
    int32_t idx_in;
    uint16_t idx;
    uint8_t layout = 0U;
    uint16_t rel = 0U;
    uint8_t binding = 0U;
    uint16_t bnum = 0U;
    const sig_binding_t *bind;
    cfg_sig_frame_u frame;
    sig_info_t info;
    const sig_field_acc_t *acc;

    if ((parse_dec(arg, &idx_in) == 0) || (idx_in < 0) ||
        (idx_in >= (int32_t)CFG_SIG_NUM)) {
        hal_sh_print("用法: sig get <sig_idx>（0..%u）\r\n", (unsigned)(CFG_SIG_NUM - 1U));
        return -1;
    }
    idx = (uint16_t)idx_in;
    if ((Sig_LayoutOf(idx, &layout, &rel) != HAL_OK) ||
        (Sig_BindingOf(layout, SIG_DIR_RX, &binding) != HAL_OK)) {
        /* 没有 RX 绑定就看 TX 影子 */
        if ((Sig_LayoutOf(idx, &layout, &rel) != HAL_OK) ||
            (Sig_BindingOf(layout, SIG_DIR_TX, &binding) != HAL_OK)) {
            hal_sh_print("sig get: 下标 %u 无绑定\r\n", (unsigned int)idx);
            return -1;
        }
    }
    bind = cfg_sig_binding(&bnum);
    acc = sig_acc(layout);
    if ((bind == NULL) || (acc == NULL)) {
        return -1;
    }
    (void)memset(&info, 0, sizeof(info));
    if (bind[binding].dir == (uint8_t)SIG_DIR_RX) {
        if (Sig_RxRead(binding, &frame, &info) != HAL_OK) {
            return -1;
        }
        hal_sh_print("q=%s seq=%u\r\n", q_name(info.quality), (unsigned int)info.seq);
    } else {
        if (Sig_TxStaged(binding, &frame) != HAL_OK) {
            return -1;
        }
        hal_sh_print("q=STAGED\r\n");
    }
    print_sig(idx, acc[rel].get(&frame));
    return 0;
}

static int cmd_sig_set(const char *arg_idx, const char *arg_raw)
{
    int32_t idx_in;
    int32_t raw;
    uint16_t idx;
    uint8_t layout = 0U;
    uint16_t rel = 0U;
    uint8_t binding = 0U;
    cfg_sig_frame_u frame;
    const sig_field_acc_t *acc;

    if ((parse_dec(arg_idx, &idx_in) == 0) || (parse_dec(arg_raw, &raw) == 0) ||
        (idx_in < 0) || (idx_in >= (int32_t)CFG_SIG_NUM)) {
        hal_sh_print("用法: sig set <sig_idx> <raw>（下标 0..%u）\r\n",
                     (unsigned)(CFG_SIG_NUM - 1U));
        return -1;
    }
    idx = (uint16_t)idx_in;
    if (Sig_LayoutOf(idx, &layout, &rel) != HAL_OK) {
        hal_sh_print("sig set: 下标 %u 越界\r\n", (unsigned int)idx);
        return -1;
    }
    if (Sig_BindingOf(layout, SIG_DIR_TX, &binding) != HAL_OK) {
        hal_sh_print("sig set: 该布局没有 TX 绑定（RX 信号不能写）\r\n");
        return -1;
    }
    acc = sig_acc(layout);
    if (acc == NULL) {
        return -1;
    }
    if (Sig_TxStaged(binding, &frame) != HAL_OK) {
        return -1;
    }
    if (!acc[rel].set(&frame, raw)) {
        hal_sh_print("sig set: %d 超出该信号位宽，拒绝（不截断）\r\n", (int)raw);
        return -1;
    }
    if (Sig_TxWrite(binding, &frame) != HAL_OK) {
        hal_sh_print("sig set: 写 Com 失败\r\n");
        return -1;
    }
    hal_sh_print("OK（已写入影子；周期帧下一拍发，事件帧需 sig send）\r\n");
    return 0;
}

static int cmd_sig_send(const char *arg)
{
    int32_t b_in;
    hal_status_t rc;

    if ((parse_dec(arg, &b_in) == 0) || (b_in < 0) ||
        (b_in >= (int32_t)CFG_SIG_BINDING_NUM)) {
        hal_sh_print("用法: sig send <binding_idx>（0..%u）\r\n",
                     (unsigned)(CFG_SIG_BINDING_NUM - 1U));
        return -1;
    }
    rc = Sig_TxRequest((uint8_t)b_in);
    if (rc == HAL_OK) {
        hal_sh_print("OK（已受理；是否上总线看 com stat 的 conf/bus_fail）\r\n");
        return 0;
    }
    if (rc == HAL_ERR_PARAM) {
        hal_sh_print("拒绝：绑定非法，或该 PDU 是周期型（周期帧按节拍发，不能提前触发）\r\n");
        return -1;
    }
    hal_sh_print("失败 rc=%d\r\n", (int)rc);
    return -1;
}

static int cmd_sig(int argc, char *argv[])
{
    if ((argc >= 2) && (argv != NULL)) {
        if (strcmp(argv[1], "list") == 0) {
            return cmd_sig_list();
        }
        if (strcmp(argv[1], "get") == 0) {
            return cmd_sig_get((argc >= 3) ? argv[2] : NULL);
        }
        if (strcmp(argv[1], "set") == 0) {
            return cmd_sig_set((argc >= 3) ? argv[2] : NULL,
                               (argc >= 4) ? argv[3] : NULL);
        }
        if (strcmp(argv[1], "send") == 0) {
            return cmd_sig_send((argc >= 3) ? argv[2] : NULL);
        }
    }
    hal_sh_print("sig list | sig get <i> | sig set <i> <raw> | sig send <binding>\r\n");
    return -1;
}

HAL_SH_EXPORT_CMD(sig, cmd_sig,
                  "sig list | sig get <i> | sig set <i> <raw> | sig send <binding>");
