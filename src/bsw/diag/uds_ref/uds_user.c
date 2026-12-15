/**
 * @file uds_user.c
 * @brief 参考 UDS 移植：服务表（八条）。
 * @details V2.0 起服务表带会话/安全约束：老五条填 0（判定仍在服务内部，行为不变），
 *          下载三件套声明"仅编程会话 + 安全等级 1"。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V2.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 * | V2.0.0 | 2026-11-03 | binbina | 新增 0x34/0x36/0x37（编程会话 + 安全等级 1）；服务表带 session_mask/security |
 */
#include "uds_user.h"

#if defined(CONFIG_BOOTLOADER)
/* Boot 服务表：与 App 的差别只有两处——
 *   ① 多一条 0x31（例程：擦除/自检/依赖/提交），仅在编程会话 + 已解锁可用；
 *   ② 0x10 允许进入编程会话（App 侧刻意拒绝，见 uds_service10.c）。
 * 0x22 保留：测试仪常先读 F186/F195 判断当前会话与版本。 */
static const Uds_ServiceType s_services[] = {
    {.sid = 0x10U, .min_len = 2U, .sub_function = true,
     .service = UdsService10_SessionControl},
    {.sid = 0x11U, .min_len = 2U, .sub_function = true,
     .service = UdsService11_ResetEcu},
    {.sid = 0x22U, .min_len = 3U, .sub_function = false,
     .service = UdsService22_ReadDataByIdentifier},
    {.sid = 0x27U, .min_len = 2U, .sub_function = false,
     .service = UdsService27_SecurityAccess},
    {.sid = 0x3EU, .min_len = 2U, .sub_function = true,
     .service = UdsService3E_TesterPresent},
    /* 0x31：刷写例程。会话/安全与下载三件套同口径（编程会话 + 等级 1），
     * 不给"没解锁就能擦槽"的口子。 */
    {.sid = 0x31U, .min_len = 4U, .sub_function = true,
     .session_mask = (uint8_t)(1U << UDS_SESSION_PROGRAMMING), .security = 1U,
     .service = UdsService31_RoutineControl},
    {.sid = 0x34U, .min_len = 3U, .sub_function = false,
     .session_mask = (uint8_t)(1U << UDS_SESSION_PROGRAMMING), .security = 1U,
     .service = UdsService34_RequestDownload},
    {.sid = 0x36U, .min_len = 3U, .sub_function = false,
     .session_mask = (uint8_t)(1U << UDS_SESSION_PROGRAMMING), .security = 1U,
     .service = UdsService36_TransferData},
    {.sid = 0x37U, .min_len = 1U, .sub_function = false,
     .session_mask = (uint8_t)(1U << UDS_SESSION_PROGRAMMING), .security = 1U,
     .service = UdsService37_RequestTransferExit}
};
#else
static const Uds_ServiceType s_services[] = {
    {.sid = 0x10U, .min_len = 2U, .sub_function = true,
     .service = UdsService10_SessionControl},
    {.sid = 0x11U, .min_len = 2U, .sub_function = true,
     .service = UdsService11_ResetEcu},
    {.sid = 0x22U, .min_len = 3U, .sub_function = false,
     .service = UdsService22_ReadDataByIdentifier},
    /* 0x27 的 sub_function 必须为 false（2026-11-01 台架口径）：
     * securityAccessType 是否带 `suppressPosRspMsgIndicationBit` 存在版本争议，
     * 而按"带"处理会让 `27 81` 执行了取 seed 却**不发响应**——台架上表现为超时，
     * 且与"27 所有子功能直接通过"的要求冲突。取 false 后 bit7 不再被解释为抑制位，
     * 子功能按 `& 0x7F` 归一，行为可预测。 */
    {.sid = 0x27U, .min_len = 2U, .sub_function = false,
     .service = UdsService27_SecurityAccess},
    {.sid = 0x3EU, .min_len = 2U, .sub_function = true,
     .service = UdsService3E_TesterPresent},
    /* 0x31：App 只有 FF02（强制确认本槽）。会话与 11 01 同口径——能复位就能确认。
     *
     * ⚠ **不能写 0x0E**：会话枚举是 DEFAULT=1 / PROGRAMMING=2 / EXTENDED=3，
     *   掩码位是 `1<<1=0x02`、`1<<2=0x04`、`1<<3=0x08`，所以 `0x0E` 是
     *   "三个会话全允许"而不是"扩展+编程"。曾按 0x0E 写过，默认会话下也能发
     *   FF02（主机用例 REF_UNKNOWN 抓到）。这里显式写 `1<<EXTENDED`。 */
    {.sid = 0x31U, .min_len = 4U, .sub_function = true,
     .session_mask = (uint8_t)(1U << UDS_SESSION_EXTENDED), .security = 1U,
     .service = UdsService31_RoutineControl},
    /* ── 下载事务三件套（0x34/0x36/0x37）──
     * session_mask = 1<<UDS_SESSION_PROGRAMMING = 0x04：只允许编程会话。
     * 不满足时由分发器回 NRC 0x7F（"本会话不支持该服务"），**不是** 0x11
     * ——0x11 的含义是"这个 SID 我根本不认识"，会让测试仪放弃整个刷写流程。
     * security = 1：必须先 27 02 解锁；未解锁回 0x33。 */
    {.sid = 0x34U, .min_len = 3U, .sub_function = false,
     .session_mask = (uint8_t)(1U << UDS_SESSION_PROGRAMMING), .security = 1U,
     .service = UdsService34_RequestDownload},
    /* min_len = 3：`36 <bsc> <至少1字节>`，纯数据为 0 的长度在服务里再判 0x13 */
    {.sid = 0x36U, .min_len = 3U, .sub_function = false,
     .session_mask = (uint8_t)(1U << UDS_SESSION_PROGRAMMING), .security = 1U,
     .service = UdsService36_TransferData},
    {.sid = 0x37U, .min_len = 1U, .sub_function = false,
     .session_mask = (uint8_t)(1U << UDS_SESSION_PROGRAMMING), .security = 1U,
     .service = UdsService37_RequestTransferExit}
};
#endif /* CONFIG_BOOTLOADER */
#if defined(CONFIG_BOOTLOADER)
_Static_assert(sizeof(s_services) / sizeof(s_services[0]) == 9U, "boot needs nine services");
#else
_Static_assert(sizeof(s_services) / sizeof(s_services[0]) == 9U,
               "nine services required (0x31 FF02 added)");
#endif

/* 移植自 ref/middleware_cva/uds/user/uds_user.c；修改点：仅登记五服务和八 DID。 */
void Uds_UserInit(UdsType *obj, const Uds_ParamsType *params)
{
    Uds_Init(obj, params);
    if ((obj != NULL) && obj->active) {
        obj->service_table = s_services;
        obj->service_num = (uint16_t)(sizeof(s_services) / sizeof(s_services[0]));
        obj->did_table = UdsRefCfg_Dids(&obj->did_num);
    }
}
