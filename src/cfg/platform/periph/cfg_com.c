/**
 * @file    cfg_com.c
 * @brief   Com 静态表（台架最小集）
 *
 * @note 与 `cfg_pdur.c` 的 I-PDU 号一一对应：收 0x010x、发 0x020x。
 * @note   周期帧（0x0202 / 0x622）的载荷由命令面 `com tx 2 <hex>` 写入 ——
 *         T12 的 codec 适配层接上后改由打包产生，本表不用动。
 *
 * @author  binbina
 * @version V1.3.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初始版本：Com 台架配置表（1 TX 事件型 + 2 RX 超时监督） |
 * | V1.1.0 | 2026-10-28 | binbina | 评审修复：访问器判空改 `NULL`（MISRA C:2012 Rule 11.9） |
 * | V1.2.0 | 2026-10-28 | binbina | 新增第三条 TX：`0x0202` **周期型 20 ms**（组 1）。T11 的周期调度在板级从未跑过、`tx_confirmed` 一直为 0，本轮补上 |
 * | V1.3.0 | 2026-10-28 | binbina | 再加 3 条同周期同组（`0x0203`~`0x0205`）：让"一拍内多 PDU 同时到期"成为**常态**，CanIf 队列因此有积压，`tx_dropped_offline` 才板级可达（M1 最后一项边角） |
 * | V1.3.1 | 2026-11-03 | binbina | 双网 EVK 测试配置与装配 |
 *
 * @ingroup cfg_com
 */

#include <stddef.h>   /* NULL —— 指针判空不用整数 0（MISRA C:2012 Rule 11.9） */

#include "periph/cfg_com.h"

/**
 * @brief TX 表
 *
 * @details 前两条是事件型（走 canif send 的手动路径），第三条是**周期型**，
 *          专门用来验证 Com 的周期调度（T11 的板级缺口：`tx_confirmed` 一直为 0）。
 * @note    周期帧放**独立 I-PDU 组 1** 且用独立 CAN ID 0x622：台架可以先关掉组 1
 *          再跑 B6/B7/B9/B10 的严格增量判据，两边互不干扰。
 * @note    周期取 20 ms：3 s 内约 150 帧，足以判抖动；又不至于把总线占满。
 */
static const cfg_com_tx_t s_tx[] = {
    { .pdu = 0x0200U, .cycle_ms = 0U,  .min_interval_ms = 10U, .group = 0U, .dlc = 8U },
    { .pdu = 0x0201U, .cycle_ms = 0U,  .min_interval_ms = 20U, .group = 0U, .dlc = 8U },
#ifdef BCM_F2_TEST_ROUTES
    { .pdu = 0x0202U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 0U, .dlc = 8U },
#else
    { .pdu = 0x0202U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 1U, .dlc = 8U },
#endif
    /* ↓ 这三条与 0x0202 **同周期、同组**：每次 MainFunction 里 4 条同时到期，
     *   而 CanIf 只有 2 个 TX 邮箱 ⇒ 后 2 条必须入队。这是真实 BCM 的常态
     *   （正式矩阵里 20 ms 口径的报文十几条，相位天然对齐）。
     *   有了常态积压，`tx_dropped_offline`（"积压撞停机"）才**板级可达** ——
     *   之前单条 20 ms 周期时每个边沿只有 1 帧，队列恒空，那条计数永远为 0。 */
#ifdef BCM_F2_TEST_ROUTES
    { .pdu = 0x0203U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 0U, .dlc = 8U },
#else
    { .pdu = 0x0203U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 1U, .dlc = 8U },
#endif
#ifdef BCM_F2_TEST_ROUTES
    { .pdu = 0x0204U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 0U, .dlc = 8U },
#else
    { .pdu = 0x0204U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 1U, .dlc = 8U },
#endif
#ifdef BCM_F2_TEST_ROUTES
    { .pdu = 0x0205U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 0U, .dlc = 8U },
#else
    { .pdu = 0x0205U, .cycle_ms = 20U, .min_interval_ms = 0U,  .group = 1U, .dlc = 8U },
#endif
};

/** @brief RX 表（首帧 500 ms、后续 200 ms：台架值，非量产） */
static const cfg_com_rx_t s_rx[] = {
#ifdef BCM_F2_TEST_ROUTES
    { .pdu = 0x0100U, .timeout_first_ms = 500U, .timeout_after_ms = 200U, .group = 1U, .dlc = 8U },
#else
    { .pdu = 0x0100U, .timeout_first_ms = 500U, .timeout_after_ms = 200U, .group = 0U, .dlc = 8U },
#endif
#ifdef BCM_F2_TEST_ROUTES
    { .pdu = 0x0101U, .timeout_first_ms = 500U, .timeout_after_ms = 200U, .group = 1U, .dlc = 8U },
#else
    { .pdu = 0x0101U, .timeout_first_ms = 500U, .timeout_after_ms = 200U, .group = 0U, .dlc = 8U },
#endif
};

const cfg_com_tx_t *cfg_com_tx(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_tx) / sizeof(s_tx[0]));
    }
    return s_tx;
}

const cfg_com_rx_t *cfg_com_rx(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_rx) / sizeof(s_rx[0]));
    }
    return s_rx;
}
