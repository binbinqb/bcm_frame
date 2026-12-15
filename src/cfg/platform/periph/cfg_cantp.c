/**
 * @file cfg_cantp.c
 * @brief CAN0 标准帧与扩展帧诊断配置。
 *
 * @warning ★★ **本文件由工具生成，不要手改** ★★
 *          真源：`tools/cfg_tool/config/bcm_l1/cfg.yaml` @ rev ebee6146c459
 *          重新生成：`python tools/cfg_tool/backend/cfg_tool/cli.py gen`
 *          校验新鲜度：`python tools/cfg_tool/backend/cfg_tool/cli.py gen --check`
 *
 *          要改 ID / PDU 归属：改 YAML 里帧的 `id` / `pdu_id` / `npdu`；
 *          要改块长/时序/寻址：改 YAML 的 `can.tp` 段。
 *
 * @details T14b 项目接口；静态资源，同一通信任务串行调用。
 *
 *          `npdu_tx` / `npdu_rx` 由**帧**派生（id 取帧的 CAN ID、canif pdu 取帧的
 *          `pdu_id`），所以"改一个 CAN ID"会同时改到这里与 `cfg_can.c`、
 *          `cfg_canif.c`，三处不可能漂。
 *
 * @author binbina
 * @version V1.1.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 建立 CanTp 平台配置与适配接口 |
 * | V1.1.0 | 2026-11-09 | binbina | 改为 cfg_tool 生成：npdu 映射由帧派生 |
 */
#include "periph/cfg_cantp.h"

static const cantp_instance_cfg_t s_instances[] = {
    { .instance = 0U, .first_nsdu = 0U, .nsdu_num = 4U, .network = 0U, .controller = 0U },
};

static const cantp_nsdu_cfg_t s_nsdus[] = {
    { .sdu = 0U, .instance = 0U, .data_npdu = 0U, .fc_npdu = 1U,
      .direction = CANTP_DIR_RX, .address_format = CANTP_ADDR_NORMAL,
      .ta_type = CANTP_TA_PHYSICAL, .data_addr_byte = 0x00U, .fc_addr_byte = 0x00U,
      .padding = 1U, .bs = 8U, .stmin_code = 0U, .wft_max = 1U, .timing = 0U,
      .max_sdu = 1024U },
    { .sdu = 1U, .instance = 0U, .data_npdu = 2U, .fc_npdu = 0U,
      .direction = CANTP_DIR_TX, .address_format = CANTP_ADDR_NORMAL,
      .ta_type = CANTP_TA_PHYSICAL, .data_addr_byte = 0x00U, .fc_addr_byte = 0x00U,
      .padding = 1U, .bs = 8U, .stmin_code = 0U, .wft_max = 1U, .timing = 0U,
      .max_sdu = 1024U },
    { .sdu = 2U, .instance = 0U, .data_npdu = 3U, .fc_npdu = CANTP_NPDU_NONE,
      .direction = CANTP_DIR_RX, .address_format = CANTP_ADDR_NORMAL,
      .ta_type = CANTP_TA_FUNCTIONAL, .data_addr_byte = 0x00U, .fc_addr_byte = 0x00U,
      .padding = 1U, .bs = 8U, .stmin_code = 0U, .wft_max = 1U, .timing = 0U,
      .max_sdu = 7U },
    { .sdu = 3U, .instance = 0U, .data_npdu = 4U, .fc_npdu = CANTP_NPDU_NONE,
      .direction = CANTP_DIR_TX, .address_format = CANTP_ADDR_NORMAL,
      .ta_type = CANTP_TA_PHYSICAL, .data_addr_byte = 0x00U, .fc_addr_byte = 0x00U,
      .padding = 1U, .bs = 8U, .stmin_code = 0U, .wft_max = 1U, .timing = 0U,
      .max_sdu = (uint16_t)CANTP_SF_MAX_NORMAL },
};

static const cantp_timing_cfg_t s_timings[] = {
    { .t_ms = 5U, .h_ms = 5U, .q_ms = 1U, .q_budget_ms = 2U,
      .a_ms = 5U, .c_ms = 2U, .r_ms = 2U, .r_peer_ms = 5U,
      .n_as_ms = 1000U, .n_ar_ms = 1000U, .n_bs_ms = 1000U, .n_cr_ms = 1000U,
      .prepare_ms = 5U, .fc_ms = 5U, .peer_n_bs_ms = 1000U, .peer_n_cr_ms = 1000U,
      .block_budget_ms = 2000U, .drain_ms = 50U },
};

static const cantp_cfg_t s_config = {
    .instances = s_instances, .instance_num = 1U,
    .nsdus = s_nsdus, .nsdu_num = 4U, .timings = s_timings, .timing_num = 1U,
};

/* 全部 29 位，取值见 `cfg_can.c` 同一段注释。
 * `canif_tx_pdu` 与数据分开（各帧有自己的 pdu_id），因为 FC 与数据的确认
 * 归属必须独立 —— 合并会让"数据发成功但 FC 没发出去"看起来像成功。 */
static const cfg_cantp_tx_map_t s_npdu_tx[] = {
    { .npdu = 1U, .canif_tx_pdu = 6U, .id = 0x18DAF956U, .id_type = HAL_CAN_ID_EXT },
    { .npdu = 2U, .canif_tx_pdu = 7U, .id = 0x18DAF956U, .id_type = HAL_CAN_ID_EXT },
    { .npdu = 4U, .canif_tx_pdu = 8U, .id = 0x18DAF956U, .id_type = HAL_CAN_ID_EXT },
};

static const cfg_cantp_rx_map_t s_npdu_rx[] = {
    { .instance = 0U, .npdu = 0U, .canif_rx_pdu = 2U,
      .id = 0x18DA56F9U, .id_type = HAL_CAN_ID_EXT },
    { .instance = 0U, .npdu = 3U, .canif_rx_pdu = 3U,
      .id = 0x18DBFFF9U, .id_type = HAL_CAN_ID_EXT },
};

static const cfg_cantp_echo_t s_echo[] = {
    { .rx_sdu = 0U, .tx_sdu = 1U },
    { .rx_sdu = 2U, .tx_sdu = 3U },
};


_Static_assert((sizeof(s_instances) / sizeof(s_instances[0])) == 1U, "instance count");
_Static_assert((sizeof(s_nsdus) / sizeof(s_nsdus[0])) == 4U, "nsdu count");
_Static_assert((sizeof(s_timings) / sizeof(s_timings[0])) == 1U, "timing count");
_Static_assert((sizeof(s_npdu_tx) / sizeof(s_npdu_tx[0])) == 3U, "tx map count");
_Static_assert((sizeof(s_npdu_rx) / sizeof(s_npdu_rx[0])) == 2U, "rx map count");
_Static_assert((sizeof(s_echo) / sizeof(s_echo[0])) == 2U, "echo map count");

const cantp_cfg_t *cfg_cantp_config(void)
{
    return &s_config;
}

const cfg_cantp_tx_map_t *cfg_cantp_npdu_tx(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_npdu_tx) / sizeof(s_npdu_tx[0]));
    }
    return s_npdu_tx;
}

const cfg_cantp_rx_map_t *cfg_cantp_npdu_rx(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_npdu_rx) / sizeof(s_npdu_rx[0]));
    }
    return s_npdu_rx;
}

const cfg_cantp_echo_t *cfg_cantp_echo(uint8_t *num)
{
    if (num != NULL) {
        *num = (uint8_t)(sizeof(s_echo) / sizeof(s_echo[0]));
    }
    return s_echo;
}
