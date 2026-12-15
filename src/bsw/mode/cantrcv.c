/**
 * @file cantrcv.c
 * @brief 收发器控制与反馈隔离
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#include "cantrcv.h"
enum { TRCV_MODE_MASK = (1U << TRCV_UNKNOWN) - 1U };
static CanTrcv_Port ports[MODE_NET_COUNT]; /**< 可独立绑定两种器件。 */
static CanTrcv_Status states[MODE_NET_COUNT]; /**< 命令、反馈和固定接线。 */
static bool ready[MODE_NET_COUNT]; /**< 是否已绑定。 */
Mode_Result CanTrcv_Init(uint8_t net, const CanTrcv_Port *p)
{
    if (net >= MODE_NET_COUNT || p == NULL || (p->modes & ~(uint32_t)TRCV_MODE_MASK) != 0U ||
        (p->fixed_normal && (p->modes != 0U || p->command != NULL)) ||
        (p->modes != 0U && p->command == NULL)) {
        return MODE_INVALID;
    }
    ports[net] = *p;
    states[net].commanded = TRCV_UNKNOWN;
    states[net].verified = TRCV_UNKNOWN;
    states[net].fixed = p->fixed_normal;
    ready[net] = true;
    return MODE_OK;
}
Mode_Result CanTrcv_SetMode(uint8_t net, CanTrcv_Mode m)
{
    Mode_Result r;
    if (net >= MODE_NET_COUNT || !ready[net] || (unsigned)m >= TRCV_UNKNOWN) {
        return MODE_INVALID;
    }
    if ((ports[net].modes & (1U << (unsigned)m)) == 0U) {
        return MODE_UNSUPPORTED;
    }
    r = ports[net].command(net, m);
    states[net].verified = TRCV_UNKNOWN;
    if (r == MODE_OK) {
        states[net].commanded = m;
    }
    return r;
}
Mode_Result CanTrcv_Refresh(uint8_t net)
{
    CanTrcv_Mode m = TRCV_UNKNOWN;
    Mode_Result r;
    if (net >= MODE_NET_COUNT || !ready[net]) {
        return MODE_INVALID;
    }
    if (!ports[net].feedback) {
        return MODE_UNSUPPORTED;
    }
    r = ports[net].feedback(net, &m);
    if (r == MODE_OK && (unsigned)m >= TRCV_UNKNOWN) {
        r = MODE_FAILED;
    }
    states[net].verified = r == MODE_OK ? m : TRCV_UNKNOWN;
    return r;
}
Mode_Result CanTrcv_ReadWake(uint8_t net, uint32_t *reason)
{
    if (net >= MODE_NET_COUNT || !ready[net] || reason == NULL) {
        return MODE_INVALID;
    }
    return ports[net].wake_reason ? ports[net].wake_reason(net, reason) : MODE_UNSUPPORTED;
}
const CanTrcv_Status *CanTrcv_GetStatus(uint8_t net)
{
    return (net < MODE_NET_COUNT && ready[net]) ? &states[net] : NULL;
}
