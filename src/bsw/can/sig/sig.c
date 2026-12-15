/**
 * @file    sig.c
 * @brief   Signal Binding 运行时：初值、新鲜度、定点、TX 影子/事件请求
 *
 * @details 本文件是**通用逻辑**，不含任何具体报文/信号知识：
 *          布局、绑定、语义全部来自 `cfg_sig.c`（生成物），
 *          位布局来自 codec（生成物），本层只做状态映射与调用编排。
 *
 * @section SIG_IMPL_RX RX 读取路径
 * @code
 *   Com_GetRxSnapshot(binding→rx_idx)      // 状态 + 历史 + 载荷 一次取出
 *     ├─ ever_received = 0  → codec init() 后用「初值对象」覆盖 → NEVER
 *     ├─ state = OK         → codec unpack(载荷)                → FRESH
 *     └─ state = TIMEOUT    → codec unpack(最后一帧载荷)        → STALE（保值，C3）
 * @endcode
 *
 * @section SIG_IMPL_TX TX 写入路径
 * @code
 *   sig_<layout>_tx_write(struct)          // 生成物：先做字段范围校验
 *     → Sig_TxWrite(binding, struct)
 *         ├─ codec pack → 影子（cfg_sig_frame_u）
 *         └─ Com_UpdateTx(tx_idx, 影子, DLC)   // 只更新载荷，不触发发送
 *   sig_<layout>_tx_request()              // 仅事件型；Binding 内部换成 Com_RequestTx
 * @endcode
 *
 * @note 影子是**结构体**而不是打包后的字节：命令面要做 read-modify-write 时，
 *       直接改结构体字段再整帧写回，不会出现"只改一个信号把同帧其他信号清零"。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版（T12）：帧级读取/写入、三态质量、初值与影子、事件请求；位布局不在本层 |
 *
 * @ingroup bsw_sig
 */

#include <stddef.h>
#include <string.h>

#include "sig.h"
#include "com.h"
#include "periph/cfg_com.h"
#include "cfg_sig.h"   /* 生成物：三张语义表（路径见 halmodel 的 SIG includes） */

/** @brief 绑定未解析时的下标哨兵 */
#define SIG_IDX_NONE  (0xFFU)

/** @brief 一个绑定的运行期解析结果（不复制配置，只存下标） */
typedef struct {
    const sig_layout_t *layout;  /**< 指向 const 布局表 */
    uint8_t  dir;                /**< @ref sig_dir_t */
    uint8_t  idx;                /**< Com 的 RX 或 TX 表下标 */
    uint8_t  shadow;             /**< TX 影子下标（RX 为 SIG_IDX_NONE） */
    uint8_t  dlc;                /**< TX DLC（RX 不用） */
    uint16_t cycle_ms;           /**< TX 周期（0 = 事件型） */
} sig_rt_t;

static sig_rt_t          s_rt[CFG_SIG_BINDING_NUM];
/* ★ 结构体影子与打包载荷必须**分开**：
 *   若共用一个缓冲，pack 会把"结构体形态的值"覆盖成"总线字节"，
 *   下一次 Sig_TxStaged 读到的就是垃圾（台架实测：连续两次 sig set，
 *   第一个信号的值变成 0、另一个字段变成 0x2D00）。
 *   分开后：struct 影子是唯一的值源，payload 只是它的派生。 */
static cfg_sig_frame_u   s_tx_struct[CFG_SIG_TX_BINDING_NUM];
static uint8_t           s_tx_payload[CFG_SIG_TX_BINDING_NUM][8];
static const sig_semantic_t *s_sem;
static uint16_t          s_sem_num;
static uint8_t           s_inited;

/** @brief 在 Com 的 RX 表里按 PDU 找下标 */
static hal_status_t find_rx_idx(uint16_t pdu, uint8_t *out)
{
    uint8_t num = 0U;
    const cfg_com_rx_t *rx = cfg_com_rx(&num);
    uint16_t i;

    for (i = 0U; i < num; i++) {
        if (rx[i].pdu == pdu) {
            *out = (uint8_t)i;
            return HAL_OK;
        }
    }
    return HAL_ERR_PARAM;
}

hal_status_t Sig_Init(void)
{
    uint16_t lnum = 0U;
    uint16_t bnum = 0U;
    uint16_t snum = 0U;
    uint8_t tx_cfg_num = 0U;
    const sig_layout_t *lay = cfg_sig_layout(&lnum);
    const sig_binding_t *bind = cfg_sig_binding(&bnum);
    const cfg_com_tx_t *tx = cfg_com_tx(&tx_cfg_num);
    uint8_t tx_n = 0U;
    uint16_t i;
    uint16_t sum = 0U;

    s_inited = 0U;
    s_sem = cfg_sig_semantic(&snum);

    if ((lay == NULL) || (bind == NULL) || (s_sem == NULL) || (bnum == 0U)) {
        return HAL_ERR_PARAM;
    }
    if (bnum != (uint16_t)CFG_SIG_BINDING_NUM) {
        return HAL_ERR_PARAM;   /* 宏与表不一致：配置漂移 */
    }

    for (i = 0U; i < bnum; i++) {
        sig_rt_t *rt = &s_rt[i];
        uint16_t j;

        if (bind[i].layout >= lnum) {
            return HAL_ERR_PARAM;
        }
        if ((bind[i].dir != (uint8_t)SIG_DIR_RX) &&
            (bind[i].dir != (uint8_t)SIG_DIR_TX)) {
            return HAL_ERR_PARAM;   /* 未知方向不能落进 TX 分支（评审 P1-1） */
        }
        rt->layout = &lay[bind[i].layout];
        rt->dir = bind[i].dir;
        rt->shadow = SIG_IDX_NONE;
        rt->dlc = 0U;
        rt->cycle_ms = 0U;

        if (rt->dir == SIG_DIR_RX) {
            hal_status_t rc = find_rx_idx(bind[i].pdu, &rt->idx);
            if (rc != HAL_OK) {
                return rc;
            }
            {
                uint8_t rnum = 0U;
                const cfg_com_rx_t *rx = cfg_com_rx(&rnum);
                if (rx[rt->idx].dlc != rt->layout->frame_len) {
                    return HAL_ERR_PARAM;   /* codec 帧长 ≠ Com DLC：解包必失败 */
                }
            }
            for (j = 0U; j < i; j++) {
                if ((s_rt[j].dir == SIG_DIR_RX) && (s_rt[j].idx == rt->idx)) {
                    return HAL_ERR_PARAM;   /* 同一 RX 表项被绑两次 */
                }
            }
        } else {
            uint16_t t;
            uint8_t found = 0U;

            for (t = 0U; t < tx_cfg_num; t++) {
                if (tx[t].pdu == bind[i].pdu) {
                    rt->idx = (uint8_t)t;
                    rt->dlc = tx[t].dlc;
                    rt->cycle_ms = tx[t].cycle_ms;
                    found = 1U;
                    break;
                }
            }
            if (found == 0U) {
                return HAL_ERR_PARAM;
            }
            if ((rt->dlc == 0U) || (rt->dlc > 8U)) {   /* 8 = CAN 经典帧上限 */
                return HAL_ERR_PARAM;
            }
            if (rt->dlc != rt->layout->frame_len) {
                return HAL_ERR_PARAM;   /* codec 帧长 ≠ Com DLC：pack 必失败 */
            }
            for (j = 0U; j < i; j++) {
                if ((s_rt[j].dir == SIG_DIR_TX) && (s_rt[j].idx == rt->idx)) {
                    return HAL_ERR_PARAM;   /* 同一 TX 表项被绑两次 */
                }
            }
            if (tx_n >= (uint8_t)CFG_SIG_TX_BINDING_NUM) {
                return HAL_ERR_PARAM;
            }
            rt->shadow = tx_n;
            /* 影子先清零再覆盖初值对象：结构体里没有语义条目的字段保持 0 */
            (void)memset(&s_tx_struct[tx_n], 0, sizeof(s_tx_struct[tx_n]));
            (void)memset(s_tx_payload[tx_n], 0, sizeof(s_tx_payload[tx_n]));
            (void)memcpy(&s_tx_struct[tx_n], rt->layout->initial,
                         (size_t)rt->layout->struct_size);
            tx_n++;
        }
    }
    if (tx_n != (uint8_t)CFG_SIG_TX_BINDING_NUM) {
        return HAL_ERR_PARAM;
    }

    for (i = 0U; i < lnum; i++) {
        if (lay[i].first_sig != sum) {
            return HAL_ERR_PARAM;   /* 区间不连续：信号会被读到别的布局 */
        }
        sum = (uint16_t)(sum + lay[i].sig_num);
        if ((lay[i].frame_len == 0U) || (lay[i].frame_len > 8U) ||
            (lay[i].struct_size == 0U) || (lay[i].initial == NULL) ||
            (lay[i].validate == NULL)) {
            return HAL_ERR_PARAM;
        }
    }
    if (sum != snum) {
        return HAL_ERR_PARAM;   /* 语义表被手工改过或与布局不一致 */
    }

    s_sem_num = snum;
    s_inited = 1U;
    return HAL_OK;
}

hal_status_t Sig_RxRead(uint8_t binding, void *out, sig_info_t *info)
{
    const sig_rt_t *rt;
    com_rx_snapshot_t snap;
    hal_status_t rc;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((binding >= (uint8_t)CFG_SIG_BINDING_NUM) || (out == NULL)) {
        return HAL_ERR_PARAM;
    }
    rt = &s_rt[binding];
    if (rt->dir != (uint8_t)SIG_DIR_RX) {
        return HAL_ERR_PARAM;
    }
    rc = Com_GetRxSnapshot(rt->idx, &snap);
    if (rc != HAL_OK) {
        return rc;
    }
    if (snap.len != rt->layout->frame_len) {
        return HAL_ERR_PARAM;   /* 先把失败挡在写 out 之前（评审 P1-1） */
    }

    rt->layout->init(out);   /* 先把结构体清零，未收到时用初值覆盖 */
    if (snap.ever_received) {
        if (rt->layout->unpack(out, snap.data, (size_t)snap.len) != 0) {
            /* 长度不符：Com 已按配置 DLC 校验过，走到这里说明配置漂移 */
            return HAL_ERR_PARAM;
        }
    } else {
        (void)memcpy(out, rt->layout->initial, (size_t)rt->layout->struct_size);
    }

    if (info != NULL) {
        if (!snap.ever_received) {
            info->quality = SIG_NEVER;
        } else if (snap.state == COM_RX_OK) {
            info->quality = SIG_FRESH;
        } else {
            info->quality = SIG_STALE;
        }
        info->rx_at_ms = snap.last_ms;
        info->seq = snap.seq;
    }
    return HAL_OK;
}

hal_status_t Sig_TxWrite(uint8_t binding, const void *in)
{
    const sig_rt_t *rt;
    hal_status_t rc;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((binding >= (uint8_t)CFG_SIG_BINDING_NUM) || (in == NULL)) {
        return HAL_ERR_PARAM;
    }
    rt = &s_rt[binding];
    if (rt->dir != (uint8_t)SIG_DIR_TX) {
        return HAL_ERR_PARAM;
    }
    /* ★ 通用入口也要校验：只靠类型化包装挡不住直接调用者（评审 P0-2）。
     * 失败路径**不改影子、不改 Com 载荷**：先 pack 到临时载荷，最后才提交。 */
    if (!rt->layout->validate(in)) {
        return HAL_ERR_PARAM;
    }
    /* ⚠ cantools 的 pack **成功时返回写入字节数**，失败返回 -EINVAL。
     * 必须核对字节数 == DLC，不能只看非负（评审 P1-1）。 */
    if (rt->layout->pack(s_tx_payload[rt->shadow], (size_t)rt->dlc, in) != (int)rt->dlc) {
        return HAL_ERR_PARAM;
    }
    rc = Com_UpdateTx(rt->idx, s_tx_payload[rt->shadow], rt->dlc);
    if (rc != HAL_OK) {
        return rc;   /* Com 拒绝时影子保持旧值，避免"影子新、载荷旧" */
    }
    (void)memcpy(&s_tx_struct[rt->shadow], in, (size_t)rt->layout->struct_size);
    return HAL_OK;
}

hal_status_t Sig_TxStaged(uint8_t binding, void *out)
{
    const sig_rt_t *rt;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((binding >= (uint8_t)CFG_SIG_BINDING_NUM) || (out == NULL)) {
        return HAL_ERR_PARAM;
    }
    rt = &s_rt[binding];
    if ((rt->dir != (uint8_t)SIG_DIR_TX) || (rt->shadow == SIG_IDX_NONE)) {
        return HAL_ERR_PARAM;
    }
    (void)memcpy(out, &s_tx_struct[rt->shadow], (size_t)rt->layout->struct_size);
    return HAL_OK;
}

hal_status_t Sig_TxRequest(uint8_t binding)
{
    const sig_rt_t *rt;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (binding >= (uint8_t)CFG_SIG_BINDING_NUM) {
        return HAL_ERR_PARAM;
    }
    rt = &s_rt[binding];
    if (rt->dir != (uint8_t)SIG_DIR_TX) {
        return HAL_ERR_PARAM;
    }
    if (rt->cycle_ms != 0U) {
        return HAL_ERR_PARAM;   /* 周期 PDU 不支持提前触发（见 com.h） */
    }
    return Com_RequestTx(rt->idx);
}

hal_status_t Sig_PhysMilli(uint16_t sig_index, int32_t raw, int32_t *phys_milli)
{
    const sig_semantic_t *s;
    int64_t num;
    int64_t total;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((sig_index >= s_sem_num) || (phys_milli == NULL)) {
        return HAL_ERR_PARAM;
    }
    s = &s_sem[sig_index];
    if (s->scale_den <= 0) {
        return HAL_ERR_PARAM;
    }
    /* ★ 受检乘法：|raw|*|num|*1000 可能超过 int64（评审 P0-3）。
     * 先算分母的绝对值，再用除法判断，避免"溢出后再检查"这种无效防护。 */
    {
        int64_t factor = (int64_t)s->scale_num * 1000;
        int64_t af = (factor < 0) ? -factor : factor;
        int64_t ar = (raw < 0) ? -(int64_t)raw : (int64_t)raw;
        if ((af != 0) && (ar > ((int64_t)INT64_MAX / af))) {
            return HAL_ERR_PARAM;
        }
    }
    num = (int64_t)raw * (int64_t)s->scale_num * 1000;
    total = (num / (int64_t)s->scale_den) + (int64_t)s->offset_milli;
    if ((total > (int64_t)INT32_MAX) || (total < (int64_t)INT32_MIN)) {
        return HAL_ERR_PARAM;   /* 回写 int32 会溢出：拒绝而不是截断 */
    }
    *phys_milli = (int32_t)total;
    return HAL_OK;
}

hal_status_t Sig_PhysToRaw(uint16_t sig_index, int32_t phys_milli, int32_t *raw)
{
    const sig_semantic_t *s;
    int64_t step;
    int64_t diff;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((sig_index >= s_sem_num) || (raw == NULL)) {
        return HAL_ERR_PARAM;
    }
    s = &s_sem[sig_index];

    /* S = scale_num×1000 / scale_den。生成期已保证 ×1000 可表示（整除），
     * 这里仍判 S>0：非正 factor 会让反算方向翻转，必须拒绝而不是"算出个数"。 */
    step = ((int64_t)s->scale_num * 1000) / (int64_t)s->scale_den;
    if (step <= 0) {
        return HAL_ERR_PARAM;
    }
    diff = (int64_t)phys_milli - (int64_t)s->offset_milli;

    /* ★ 默认精确：除不尽就拒绝。不允许静默截断/四舍五入 —— 那会让上层
     *   以为"写进去的就是这个值"，而总线上的码对应另一个工程量。 */
    if ((diff % step) != 0) {
        return HAL_ERR_PARAM;
    }
    diff /= step;
    if ((diff > (int64_t)INT32_MAX) || (diff < (int64_t)INT32_MIN)) {
        return HAL_ERR_PARAM;
    }
    *raw = (int32_t)diff;
    return HAL_OK;
}

hal_status_t Sig_EnumName(uint16_t sig_index, int32_t raw, const char **name)
{
    const sig_semantic_t *s;
    uint8_t i;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((sig_index >= s_sem_num) || (name == NULL)) {
        return HAL_ERR_PARAM;
    }
    s = &s_sem[sig_index];
    if ((s->choices == NULL) || (s->choice_num == 0U)) {
        return HAL_ERR_PARAM;   /* 无枚举的信号不提供名字 */
    }
    for (i = 0U; i < s->choice_num; i++) {
        if (s->choices[i].raw == raw) {
            *name = s->choices[i].name;
            return HAL_OK;
        }
    }
    return HAL_ERR_PARAM;       /* 值不在枚举表内（不是有效枚举值） */
}

hal_status_t Sig_LayoutOf(uint16_t sig_index, uint8_t *layout, uint16_t *rel_idx)
{
    uint16_t lnum = 0U;
    const sig_layout_t *lay;
    uint16_t i;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((sig_index >= s_sem_num) || (layout == NULL) || (rel_idx == NULL)) {
        return HAL_ERR_PARAM;
    }
    lay = cfg_sig_layout(&lnum);
    for (i = 0U; i < lnum; i++) {
        if ((sig_index >= lay[i].first_sig) &&
            (sig_index < (uint16_t)(lay[i].first_sig + lay[i].sig_num))) {
            *layout = (uint8_t)i;
            *rel_idx = (uint16_t)(sig_index - lay[i].first_sig);
            return HAL_OK;
        }
    }
    return HAL_ERR_PARAM;
}

hal_status_t Sig_BindingOf(uint8_t layout, sig_dir_t dir, uint8_t *binding)
{
    uint16_t lnum = 0U;
    const sig_layout_t *lay;
    uint8_t i;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (binding == NULL) {
        return HAL_ERR_PARAM;
    }
    lay = cfg_sig_layout(&lnum);
    if (layout >= lnum) {
        return HAL_ERR_PARAM;
    }
    for (i = 0U; i < (uint8_t)CFG_SIG_BINDING_NUM; i++) {
        if ((s_rt[i].layout == &lay[layout]) && (s_rt[i].dir == (uint8_t)dir)) {
            *binding = i;
            return HAL_OK;
        }
    }
    return HAL_ERR_PARAM;
}

hal_status_t Sig_Semantic(uint16_t sig_index, const sig_semantic_t **out)
{
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((sig_index >= s_sem_num) || (out == NULL)) {
        return HAL_ERR_PARAM;
    }
    *out = &s_sem[sig_index];
    return HAL_OK;
}
