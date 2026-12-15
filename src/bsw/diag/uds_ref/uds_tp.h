/**
 * @file uds_tp.h
 * @brief T16a 参考 UDS 移植：项目隔离端口。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#ifndef UDS_REF_TP_H
#define UDS_REF_TP_H
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    void *user; /**< 静态端点描述；初始化至停机期间有效。 */
    uint32_t (*now_ms)(void *user); /**< 单调毫秒，允许模 32 位回绕。 */
    bool (*rx_take)(void *user, uint8_t *buf, uint16_t cap,
        uint16_t *len, bool *is_func); /**< 有界取完整包并归还租约；无包返回 false。 */
    bool (*tx_send)(void *user, const uint8_t *buf, uint16_t len); /**< 复制受理。 */
    bool (*tx_busy)(void *user); /**< 在途、隔离或未清退均为 true，查询失败关闭。 */
} uds_tp_t;
#endif
