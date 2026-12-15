/**
 * @file uds_service11.c
 * @brief T16a 参考 UDS 移植：hardReset 门控与确认提交。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#include "../uds_user.h"

/* 移植自 ref/middleware_cva/uds/user/uds_service11.c；保留子功能解析。
 * 修改点：只支持 hardReset；两字节响应，增加会话、安全及确认后真实复位。
 */
Uds_ResultType UdsService11_ResetEcu(UdsType *obj, const uint8_t *msg, uint16_t len,
                                     Uds_OpStatusType op)
{
    const uint8_t response[2] = {0x51U, 0x01U};
    uint8_t nrc = 0U;
#if defined(CONFIG_BOOTLOADER)
    /* Boot：编程会话里必须能发 11 01 —— 那是"刷完了，重启进新镜像"的唯一出口。
     * App 侧仍只允许扩展会话（App 没有编程会话这回事）。 */
    if ((obj->session != UDS_SESSION_EXTENDED) &&
        (obj->session != UDS_SESSION_PROGRAMMING)) {
#else
    if (obj->session != UDS_SESSION_EXTENDED) {
#endif
        nrc = 0x7FU;
    } else if ((msg[1] & 0x7FU) != 1U) {
        nrc = 0x12U;
    } else if (len != 2U) {
        nrc = 0x13U;
    } else if (obj->securityLevel != 1U) {
        nrc = 0x33U;
    } else {
        /* 已通过所有门控，等待响应确认及全端点屏障。 */
    }
    if (nrc != 0U) {
        (void)Uds_NegativeResponse(obj, 0x11U, nrc);
    } else if (Uds_PositiveResponse(obj, response, 2U)) {
        obj->reset_pending = true;
    } else {
        /* 发送拒绝不产生复位候选。 */
    }
    (void)op;
    return UDS_RES_DONE;
}
