/**
 * @file uds_service10.c
 * @brief T16a 参考 UDS 移植：目标会话候选与计时响应。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#include "../uds_user.h"

/* 移植自 ref/middleware_cva/uds/user/uds_service10.c；保留目标会话计时响应。
 * 修改点：编程 PREPARE 固定拒绝；会话与安全在响应完整成功后提交。
 */
Uds_ResultType UdsService10_SessionControl(UdsType *obj, const uint8_t *msg, uint16_t len,
                                           Uds_OpStatusType op)
{
    uint8_t sub = msg[1] & 0x7FU;
    uint8_t response[6] = {0x50U, sub, 0U, 0U, 0U, 0U};
    if (len != 2U) {
        (void)Uds_NegativeResponse(obj, 0x10U, 0x13U);
        return UDS_RES_DONE;
    }
    if (sub == UDS_SESSION_PROGRAMMING) {
#if !defined(CONFIG_BOOTLOADER)
        /* App：编程会话只在 Boot 里存在。App 回 0x22/0x33 是刻意的——
         * App 若"假装"进了编程会话，测试仪下一步就会发 0x34，App 只能回 0x7F。 */
        (void)Uds_NegativeResponse(obj, 0x10U, obj->securityLevel == 1U ? 0x22U : 0x33U);
        return UDS_RES_DONE;
#endif
        /* Boot：编程会话就是驻留的业务本身，直接进入。
         * 安全等级不在这里判——34/36/37/31 的服务表项要求 security = 1。 */
    } else if ((sub != UDS_SESSION_DEFAULT) && (sub != UDS_SESSION_EXTENDED)) {
        (void)Uds_NegativeResponse(obj, 0x10U, 0x12U);
        return UDS_RES_DONE;
    }
    response[2] = (uint8_t)(obj->params.p2Server_ms >> 8U);
    response[3] = (uint8_t)(obj->params.p2Server_ms & 0xFFU);
    response[4] = (uint8_t)(obj->params.p2xServer_10ms >> 8U);
    response[5] = (uint8_t)(obj->params.p2xServer_10ms & 0xFFU);
    if (Uds_PositiveResponse(obj, response, 6U)) {
        obj->candidate_session = sub;
    }
    (void)op;
    return UDS_RES_DONE;
}
