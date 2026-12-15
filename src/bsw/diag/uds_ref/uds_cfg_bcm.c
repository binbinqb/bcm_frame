/**
 * @file uds_cfg_bcm.c
 * @brief T16a 参考 UDS 移植：八 DID 与共享计时参数。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.0.1
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 * | V1.0.1 | 2026-11-02 | binbina | F186 显式声明 SESSION 数据源，取代"bytes 为 NULL 即动态"的隐式约定 |
 */
#include "uds_user.h"

static const uint8_t s_vin[] = "TESTVIN1234567890";
static const uint8_t s_part[] = "BCM-DEMO-001";
static const uint8_t s_serial[] = "DEMO00000001";
static const uint8_t s_version[] = "T16A0001";
static const uint8_t s_config[] = {0U, 1U};
static const uint8_t s_probe[] = {0x54U, 0x45U, 0x53U, 0x54U};

/**
 * @brief 槽信息 DID（F1F0）的 RAM 缓冲：8 B
 * @details [0]=活动槽 [1]=刷写目标槽 [2]=A 状态 [3]=B 状态
 *          [4..5]=A 版本(小端) [6..7]=B 版本(小端)
 *          Boot 在驻留/提交后刷新；App 在初始化时填"自己在哪个槽跑"。
 *          目标槽 = 0xFF 表示"App 侧不适用（刷写在 Boot 里做）"。
 */
static uint8_t s_slot_info[] = {0U, 0xFFU, 0U, 0U, 0U, 0U, 0U, 0U};

void UdsRefCfg_SetSlotInfo(uint8_t active, uint8_t target, uint8_t a_state,
                           uint8_t b_state, uint16_t a_ver, uint16_t b_ver)
{
    s_slot_info[0] = active;
    s_slot_info[1] = target;
    s_slot_info[2] = a_state;
    s_slot_info[3] = b_state;
    s_slot_info[4] = (uint8_t)(a_ver & 0xFFU);
    s_slot_info[5] = (uint8_t)(a_ver >> 8U);
    s_slot_info[6] = (uint8_t)(b_ver & 0xFFU);
    s_slot_info[7] = (uint8_t)(b_ver >> 8U);
}

const uint8_t *UdsRefCfg_SlotInfo(void)
{
    return s_slot_info;
}
static const Uds_DidType s_dids[] = {
    {.did = 0xF186U, .length = 1U, .session_mask = 0x0EU, .security = 0U,
     .readable = true, .src = UDS_DID_SRC_SESSION, .bytes = NULL},
    {.did = 0xF190U, .length = 17U, .session_mask = 0x0EU, .security = 0U,
     .readable = true, .bytes = s_vin},
    {.did = 0xF187U, .length = 12U, .session_mask = 0x0EU, .security = 0U,
     .readable = true, .bytes = s_part},
    {.did = 0xF18CU, .length = 12U, .session_mask = 0x0EU, .security = 0U,
     .readable = true, .bytes = s_serial},
    {.did = 0xF195U, .length = 8U, .session_mask = 0x0EU, .security = 0U,
     .readable = true, .bytes = s_version},
    {.did = 0xF200U, .length = 2U, .session_mask = 0x0EU, .security = 0U,
     .readable = true, .bytes = s_config},
    {.did = 0xF201U, .length = 2U, .session_mask = 0x0CU, .security = 0U,
     .readable = true, .bytes = s_config},
    {.did = 0xF202U, .length = 4U, .session_mask = 0x0EU, .security = 1U,
     .readable = true, .bytes = s_probe},
    /* F1F0：槽信息。默认会话也允许读——测试仪**在进编程会话之前**就要知道
     * 往哪个槽刷（目标槽 = 非活动槽）。内容见 s_slot_info 的注释。
     *
     * ⚠ `session_mask = 0x0E` 而**不是 0x0F**：会话枚举是 DEFAULT=1 /
     *   PROGRAMMING=2 / EXTENDED=3，掩码位分别是 0x02/0x04/0x08，所以
     *   "三个会话都允许" = 0x0E。bit0（0x01）对应不存在的 session=0，
     *   写成 0x0F 是无效位（R42 会拒掉）。 */
    {.did = 0xF1F0U, .length = 8U, .session_mask = 0x0EU, .security = 0U,
     .readable = true, .bytes = s_slot_info}
};
static const Uds_ParamsType s_params = {
    .p2Server_ms = 50U, .p2xServer_10ms = 200U, .s3Server_ms = 5000U
};
_Static_assert(sizeof(s_dids) / sizeof(s_dids[0]) == 9U, "nine DIDs (F1F0 added)");
_Static_assert(sizeof(s_vin) == 18U, "VIN is 17 bytes plus terminator");
_Static_assert(sizeof(s_part) == 13U, "part is 12 bytes plus terminator");
_Static_assert(sizeof(s_serial) == 13U, "serial is 12 bytes plus terminator");
_Static_assert(sizeof(s_version) == 9U, "version is 8 bytes plus terminator");

const Uds_DidType *UdsRefCfg_Dids(uint16_t *num)
{
    if (num != NULL) {
        *num = (uint16_t)(sizeof(s_dids) / sizeof(s_dids[0]));
    }
    return s_dids;
}

const Uds_ParamsType *UdsRefCfg_Params(void)
{
    return &s_params;
}
