/**
 * @file uds_service3e.c
 * @brief T16a 参考 UDS 移植：TesterPresent 与正响应抑制。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#include "../uds_user.h"

/* 移植自 ref/middleware_cva/uds/user/uds_service3E.c；保留长度和子功能检查。
 * 修改点：传输返回结果由统一响应函数计故障，S3 由主循环更新。
 */
Uds_ResultType UdsService3E_TesterPresent(UdsType *obj, const uint8_t *msg, uint16_t len,
                                          Uds_OpStatusType op)
{
    const uint8_t response[2] = {0x7EU, 0U};
    if (len != 2U) {
        (void)Uds_NegativeResponse(obj, 0x3EU, 0x13U);
    } else if ((msg[1] & 0x7FU) != 0U) {
        (void)Uds_NegativeResponse(obj, 0x3EU, 0x12U);
    } else {
        (void)Uds_PositiveResponse(obj, response, 2U);
    }
    (void)op;
    return UDS_RES_DONE;
}
