/**
 * @file    cfg_pdur.c
 * @brief   PduR / LSduR 静态表（EVK / CVM0146，**台架最小集**）
 *
 * @details 与 `cfg_canif.c` 的两条 RxPdu / 两条 TxPdu 一一对应：
 *
 * | 方向 | 下层 PduId | 上层 I-PDU | 目的 | 组 |
 * |---|---|---|---|---|
 * | RX | 0（0x621 std） | 0x0100 | Com | 0 |
 * | RX | 1（0x123 ext） | 0x0101 | Com | 0 |
 * | TX | — | 0x0200 | → TxPdu 0 | 0 |
 * | TX | — | 0x0201 | → TxPdu 1 | 0 |
 *
 * @note  T14b 的 TP 直连 CanIf TP 链路，LSDUR_OWNER_CANTP 预留不用。
 * @note  上层 Com 已于 T11 接入（`board_init` 的 com 步注册到 `PDUR_DEST_COM`）；
 *        若 Com 未注册或未初始化，PduR 会把帧计为 `rx_no_upper` 并丢弃 ——
 *        这是"已路由到上层、但上层还没来"的可观测状态，与 CanIf 的
 *        `rx_no_link`（没挂链路）严格区分。
 * @warning 改 `cfg_canif` 的 PduId 顺序时必须同批改这里；两边错位的表现是
 *        "CanIf 有计数、PduR 的 unknown 增长"，不会编译报错。
 * @warning **表项不得重叠**：同一 `lower_pdu` 出现两次、或同一 `upper_pdu`
 *        出现两次，`PduR_Init` 会直接返回 `HAL_ERR_PARAM` 让装配失败。
 *        理由是查表"命中第一条就 break"，重复项的后一条**永久无效**，
 *        现象与"根本没配"完全一样（见 test_pdur 的 dup_rx / dup_tx 负对照）。
 *
 * @author  binbina
 * @version V1.3.1
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.3.0 | 2026-10-28 | binbina | 新增 TX 路由 `0x0203`~`0x0205` → PduId 3~5（组 1）与对应 LSduR 归属，制造常态积压 |
 * | V1.2.0 | 2026-10-28 | binbina | 新增 TX 路由 `0x0202` → CanIf PduId 2，**独立路由组 1**（台架要先关组跑严格增量判据）；LSduR 补 `(2, TX)` 归属 |
 * | V1.1.0 | 2026-10-28 | binbina | 评审修正：头注释仍写"当前没有 Com"（T11 已接入），改为实际状态；补"表项不得重叠"约束说明 |
 * | V1.3.1 | 2026-11-01 | binbina | 注明 TP 直连与 LSduR 预留裁定，逻辑不变 |
 * | V1.3.2 | 2026-11-03 | binbina | 双网 EVK 测试配置与装配 |
 *
 * @ingroup cfg_pdur
 */

#include <stddef.h>   /* NULL —— 指针判空不用整数 0（MISRA C:2012 Rule 11.9） */

#include "periph/cfg_pdur.h"

/** @brief IF 接收路由表 */
static const cfg_pdur_rx_if_t s_rx_if[] = {
#ifdef BCM_F2_TEST_ROUTES
    { .lower_pdu = 0U, .upper_pdu = CFG_PDUR_PDU_RX_STAT, .dest = PDUR_DEST_COM, .group = 1U },
#else
    { .lower_pdu = 0U, .upper_pdu = CFG_PDUR_PDU_RX_STAT, .dest = PDUR_DEST_COM, .group = 0U },
#endif
#ifdef BCM_F2_TEST_ROUTES
    { .lower_pdu = 1U, .upper_pdu = CFG_PDUR_PDU_RX_CMD,  .dest = PDUR_DEST_COM, .group = 1U },
#else
    { .lower_pdu = 1U, .upper_pdu = CFG_PDUR_PDU_RX_CMD,  .dest = PDUR_DEST_COM, .group = 0U },
#endif
};

/** @brief IF 发送路由表 */
static const cfg_pdur_tx_if_t s_tx_if[] = {
    { .upper_pdu = CFG_PDUR_PDU_TX_STAT, .lower_pdu = 0U, .dest = PDUR_DEST_COM, .group = 0U },
    { .upper_pdu = CFG_PDUR_PDU_TX_CMD,  .lower_pdu = 1U, .dest = PDUR_DEST_COM, .group = 0U },
    /* 周期帧走独立路由组 1：台架要在"关掉周期"的状态下跑严格增量判据
     * （B6/B7 的 done +1、B9/B10 的 acc +2），周期帧若混在组 0 里会把增量搅乱。 */
#ifdef BCM_F2_TEST_ROUTES
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD, .lower_pdu = 2U, .dest = PDUR_DEST_COM, .group = 0U },
#else
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD, .lower_pdu = 2U, .dest = PDUR_DEST_COM, .group = 1U },
#endif
#ifdef BCM_F2_TEST_ROUTES
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD3, .lower_pdu = 3U, .dest = PDUR_DEST_COM, .group = 0U },
#else
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD3, .lower_pdu = 3U, .dest = PDUR_DEST_COM, .group = 1U },
#endif
#ifdef BCM_F2_TEST_ROUTES
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD4, .lower_pdu = 4U, .dest = PDUR_DEST_COM, .group = 0U },
#else
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD4, .lower_pdu = 4U, .dest = PDUR_DEST_COM, .group = 1U },
#endif
#ifdef BCM_F2_TEST_ROUTES
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD5, .lower_pdu = 5U, .dest = PDUR_DEST_COM, .group = 0U },
#else
    { .upper_pdu = CFG_PDUR_PDU_TX_PERIOD5, .lower_pdu = 5U, .dest = PDUR_DEST_COM, .group = 1U },
#endif
};

/**
 * @brief LSduR 分发表
 * @note  首版只有 PduR 一个真实归属；TP/NM 条目等 T14/T31 接入后再加，
 *        现在**故意不预留假条目**——未知归属必须走"拒绝 + 计数"这条路。
 */
static const cfg_lsdur_lower_t s_lsdur[] = {
    /* 收发各一条：CanIf 的 RxPduId / TxPduId 是独立编号空间，
     * 数值同为 0/1 但是四个不同的对象，所以方向必须写出来。 */
    { .lower_pdu = 0U, .dir = LSDUR_DIR_RX, .owner = LSDUR_OWNER_PDUR },
    { .lower_pdu = 1U, .dir = LSDUR_DIR_RX, .owner = LSDUR_OWNER_PDUR },
    { .lower_pdu = 0U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_PDUR },
    { .lower_pdu = 1U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_PDUR },
    { .lower_pdu = 2U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_PDUR },
    { .lower_pdu = 3U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_PDUR },
    { .lower_pdu = 4U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_PDUR },
    { .lower_pdu = 5U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_PDUR },
#ifdef BCM_F2_TEST_ROUTES
    { .lower_pdu = 4U, .dir = LSDUR_DIR_RX, .owner = LSDUR_OWNER_CANNM },
    { .lower_pdu = 5U, .dir = LSDUR_DIR_RX, .owner = LSDUR_OWNER_CANNM },
    { .lower_pdu = 10U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_CANNM },
    { .lower_pdu = 11U, .dir = LSDUR_DIR_TX, .owner = LSDUR_OWNER_CANNM },
#endif
};

const cfg_pdur_rx_if_t *cfg_pdur_rx_if(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_rx_if) / sizeof(s_rx_if[0]));
    }
    return s_rx_if;
}

const cfg_pdur_tx_if_t *cfg_pdur_tx_if(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_tx_if) / sizeof(s_tx_if[0]));
    }
    return s_tx_if;
}

const cfg_lsdur_lower_t *cfg_lsdur_lower(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_lsdur) / sizeof(s_lsdur[0]));
    }
    return s_lsdur;
}
