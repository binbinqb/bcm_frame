/**
 * @file    cfg_canif.c
 * @brief   CanIf 的板级 HRH/PDU 表（EVK / CVM0146，**台架最小集**）
 *
 * @warning ★★ **本文件由工具生成，不要手改** ★★
 *          真源：`tools/cfg_tool/config/bcm_l1/cfg.yaml` @ rev ebee6146c459
 *          重新生成：`python tools/cfg_tool/backend/cfg_tool/cli.py gen`
 *          校验新鲜度：`python tools/cfg_tool/backend/cfg_tool/cli.py gen --check`
 *
 *          要加/改 PDU 请改 YAML：帧加一条 `frames:` 项并给 `pdu_id`。
 *
 * @details 表成员由"帧"派生：
 *          - `s_rx[]`：`direction=rx` 且给了 `pdu_id` 的帧，按 `pdu_id` 排序；
 *          - `s_hrh[]`：同上；`mb` 由"该帧在本通道滤波表里的下标"派生；
 *          - `s_tx[]`：`direction=tx` 的帧，按 `pdu_id` 排序。
 *
 *          TP 仅 CAN0 收发，CAN1 保持 IF 回环，避免自产 FC 经另一控制器回灌。
 *          台架接法：CAN0 与 CAN1 对接（或用 Kvaser 桥接），CAN0 发、CAN1 收。
 *          "发在 0、收在 1"是刻意的 —— 收发在同一个控制器上时，"RX 通路真的通了"
 *          会被自收回环变成一句无法证伪的话。
 *
 * @warning 邮箱号必须与 `cfg_can.c` 的接收滤波表**逐项对应**（第 i 条滤波项 = MB i）。
 *          生成器已按此派生 `mb`；两边不一致的后果是"帧收到了但找不到 HRH"，
 *          表现为 `canif stat` 的 `rx_no_hrh` 增长 —— 不会编译报错。
 *
 * @warning **本表的 `controller` 字段就是 CanIf 的实例依赖**：TX 用 CAN0，HRH 用 CAN0/1。
 *          改 YAML 里帧的 `bus` 会同时改变这里与 `cfg_can.c` 的归属，但**不会**自动
 *          改 `scripts/halmodel.py` 的 `requires` 与 Kconfig 的 help —— 那两处是
 *          "人读的约束入口"，需同批改（评审 RC-03）。
 *
 * @author  binbina
 * @version V2.5.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V2.4.0 | 2026-11-03 | binbina | 诊断 ID 对齐 Q/FT R487 与 IDM DiagData（29 位） |
 * | V2.5.0 | 2026-11-09 | binbina | 改为 cfg_tool 生成：表成员与 `mb` 由帧派生，删去手写邮箱号 |
 *
 * @ingroup cfg_canif
 */

#include "periph/cfg_canif.h"

/**
 * @brief RxPdu 平表：**全局顺序 = RxPduId**
 * @note  HRH 用 `rx_first/rx_num` 指向本表的一段，故 RxPduId 天然唯一。
 */

static const cfg_canif_rx_pdu_t s_rx[] = {
    /* RxPduId 0：CAN1_BODY/MB0 */
    { .id = 0x621U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD,
      .dlc = 8U, .link = CANIF_LINK_IF },
    /* RxPduId 1：CAN1_BODY/MB1 */
    { .id = 0x123U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT,
      .dlc = 8U, .link = CANIF_LINK_IF },
    /* 诊断：**29 位**，值取自 Q/FT R487 + IDM DiagData V1.1 `1.General`
     *   物理请求 0x18DA56F9（18DA + ECU 0x56 + 诊断仪 0xF9）
     *   功能请求 0x18DBFFF9（18DB + 功能地址 0xFF + 诊断仪 0xF9）
     *   响应   0x18DAF956（18DA + 诊断仪 0xF9 + ECU 0x56）
     * 三条全是扩展帧：**不要**按 ID 数值判断长短帧，IDE 由本表决定。
     */
    { .id = 0x18DA56F9U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT,
      .dlc = 8U, .link = CANIF_LINK_TP },
    /* RxPduId 3：CAN0_BODY/MB3 */
    { .id = 0x18DBFFF9U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT,
      .dlc = 8U, .link = CANIF_LINK_TP },
#ifdef BCM_F2_TEST_ROUTES
    /* RxPduId 4：CAN0_BODY/MB4 */
    { .id = 0x510U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD,
      .dlc = 8U, .link = CANIF_LINK_NM },
    /* RxPduId 5：CAN1_BODY/MB2 */
    { .id = 0x520U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD,
      .dlc = 8U, .link = CANIF_LINK_NM },
#endif
};

/** @brief HRH 表：由登记的 rx 帧派生（mb = 该帧在本通道滤波表里的下标） */
static const cfg_canif_hrh_t s_hrh[] = {
    { .controller = 1U, .mb = 0U, .sw_filter = 1U, .rx_first = 0U, .rx_num = 1U },
    { .controller = 1U, .mb = 1U, .sw_filter = 1U, .rx_first = 1U, .rx_num = 1U },
    { .controller = 0U, .mb = 2U, .sw_filter = 1U, .rx_first = 2U, .rx_num = 1U },
    { .controller = 0U, .mb = 3U, .sw_filter = 1U, .rx_first = 3U, .rx_num = 1U },
#ifdef BCM_F2_TEST_ROUTES
    { .controller = 0U, .mb = 4U, .sw_filter = 1U, .rx_first = 4U, .rx_num = 1U },
    { .controller = 1U, .mb = 2U, .sw_filter = 1U, .rx_first = 5U, .rx_num = 1U },
#endif
};

/** @brief 发送表：CAN0 上 IF 与 TP 的独立 PDU，按表中深度缓冲 */
static const cfg_canif_tx_pdu_t s_tx[] = {
    /* PduId 0：周期状态类 —— 深度 4，吸收"同一拍多条到点、邮箱只有 2 个"的突发
     */
    { .id = 0x621U, .id_type = HAL_CAN_ID_STD, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_IF },
    /* PduId 1：事件/控制类 —— 深度 1：宁可拒绝，也不把两条命令合并成一条。
     * 注意 ID 数值 0x123 < 0x800，但仍按**扩展帧**发送（IDE 由表决定，不看数值）。
     */
    { .id = 0x123U, .id_type = HAL_CAN_ID_EXT, .controller = 0U, .dlc = 8U,
      .buf_depth = 1U, .link = CANIF_LINK_IF },
    /* PduId 2：Com 的周期帧（T11 验证用）。**独立 ID**，不与 0x621/0x123 共用 ——
     * 否则台架"canif send 0 的 done 增量"会被周期帧污染，判据只能放宽成 >=1。
     */
    { .id = 0x622U, .id_type = HAL_CAN_ID_STD, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_IF },
    { .id = 0x623U, .id_type = HAL_CAN_ID_STD, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_IF },
    { .id = 0x624U, .id_type = HAL_CAN_ID_STD, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_IF },
    { .id = 0x625U, .id_type = HAL_CAN_ID_STD, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_IF },
    { .id = 0x18DAF956U, .id_type = HAL_CAN_ID_EXT, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_TP },
    { .id = 0x18DAF956U, .id_type = HAL_CAN_ID_EXT, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_TP },
    { .id = 0x18DAF956U, .id_type = HAL_CAN_ID_EXT, .controller = 0U, .dlc = 8U,
      .buf_depth = 4U, .link = CANIF_LINK_TP },
#ifdef BCM_F2_TEST_ROUTES
    { .id = 0x511U, .id_type = HAL_CAN_ID_STD, .controller = 0U, .dlc = 8U,
      .buf_depth = 0U, .link = CANIF_LINK_NM },
    { .id = 0x521U, .id_type = HAL_CAN_ID_STD, .controller = 1U, .dlc = 8U,
      .buf_depth = 0U, .link = CANIF_LINK_NM },
#endif
};

/* 表长与宏必须一致：宏写小了会静默丢掉后面的条目（加了 Com 周期帧 0x622 就是
 * 这么漏的 —— 表里三行、宏仍写 2，第三条永远发不出去且没有任何报错）。
 * 计数宏在 `cfg_canif.h` 里手写（有 F2 分叉），由下面三条断言守住一致性：
 * 宏与表长不等就编译失败，不会静默漏。 */
_Static_assert((sizeof(s_tx) / sizeof(s_tx[0])) == (unsigned)CFG_CANIF_TX_PDU_NUM,
               "s_tx entries must equal CFG_CANIF_TX_PDU_NUM");
_Static_assert((sizeof(s_rx) / sizeof(s_rx[0])) == (unsigned)CFG_CANIF_RX_PDU_NUM,
               "s_rx entries must equal CFG_CANIF_RX_PDU_NUM");
_Static_assert((sizeof(s_hrh) / sizeof(s_hrh[0])) == (unsigned)CFG_CANIF_HRH_NUM,
               "s_hrh entries must equal CFG_CANIF_HRH_NUM");

/* 容量天花板：`canif_pdu_id_t`、HRH 的 `rx_first` / `rx_num` 都是 **uint8_t**。
 * 表长超过 255 时 `rx_first + j` 会被静默截断成**另一个 PDU 号** —— 那不是"配多了"，
 * 是"配串了"：报文被交给不认识它的处理者，且任何计数器都看不出来。
 * 正式矩阵 49 条离上限还远；这条断言把天花板写死，将来加到 256 条时先在编译期报错。 */
_Static_assert(CFG_CANIF_RX_PDU_NUM <= 255U,
               "CFG_CANIF_RX_PDU_NUM must fit canif_pdu_id_t (uint8_t)");
_Static_assert(CFG_CANIF_TX_PDU_NUM <= 255U,
               "CFG_CANIF_TX_PDU_NUM must fit canif_pdu_id_t (uint8_t)");
_Static_assert(CFG_CANIF_HRH_NUM <= 255U,
               "CFG_CANIF_HRH_NUM must fit uint8_t index");

/** @brief 板级 CanIf 配置（CanIf 初始化时只读） */
const cfg_canif_t cfg_canif = {
    .hrh = s_hrh,
    .rx  = s_rx,
    .tx  = s_tx,
};
