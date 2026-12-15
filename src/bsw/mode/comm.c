/**
 * @file comm.c
 * @brief 每网络请求仲裁和限时诊断占用
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#include "comm.h"
#include <string.h>
typedef struct {
    ComM_Status status;
    Mode_Level users[MODE_USERS];
    uint32_t diag_until_ms, deadline_ms;
    bool diag, blocked, programming;
} ComM_Net;
static ComM_Net networks[MODE_NET_COUNT]; /**< 网络独立的用户和事务。 */
static ComM_Send submit; /**< CanSM 请求接缝。 */
static uint32_t budget_ms; /**< 确认时限。 */
Mode_Result ComM_Init(ComM_Send send, uint32_t timeout_ms)
{
    uint8_t i;
    if ((send == NULL) || (timeout_ms == 0U) || (timeout_ms > INT32_MAX)) {
        return MODE_INVALID;
    }
    memset(networks, 0, sizeof(networks));
    for (i = 0U; i < MODE_NET_COUNT; i++) {
        networks[i].status.actual = MODE_UNKNOWN;
    }
    submit = send;
    budget_ms = timeout_ms;
    return MODE_OK;
}
Mode_Result ComM_Request(uint8_t net, uint8_t user, Mode_Level mode)
{
    if ((submit == NULL) || (net >= MODE_NET_COUNT) || (user >= MODE_USERS) ||
        ((unsigned)mode > MODE_FULL)) {
        return MODE_INVALID;
    }
    networks[net].users[user] = mode;
    return MODE_OK;
}
Mode_Result ComM_HoldDiagnostic(uint8_t net, uint32_t now_ms, uint32_t lease_ms)
{
    if ((submit == NULL) || (net >= MODE_NET_COUNT) || (lease_ms == 0U) || (lease_ms > INT32_MAX)) {
        return MODE_INVALID;
    }
    networks[net].diag = true;
    networks[net].diag_until_ms = now_ms + lease_ms;
    return MODE_OK;
}
Mode_Result ComM_ReleaseDiagnostic(uint8_t net)
{
    if ((submit == NULL) || (net >= MODE_NET_COUNT)) {
        return MODE_INVALID;
    }
    networks[net].diag = false;
    return MODE_OK;
}
Mode_Result ComM_SetProgramming(uint8_t net, bool held)
{
    if (submit == NULL || net >= MODE_NET_COUNT) {
        return MODE_INVALID;
    }
    networks[net].programming = held;
    return MODE_OK;
}
void ComM_MainFunction(uint8_t net, uint32_t now_ms, bool nm_keeps_network)
{
    uint8_t i;
    Mode_Level goal;
    ComM_Net *n;
    if ((submit == NULL) || (net >= MODE_NET_COUNT)) {
        return;
    }
    n = &networks[net];
    if (n->diag && Mode_Due(now_ms, n->diag_until_ms)) {
        n->diag = false;
    }
    n->status.diagnostic_held = n->diag;
    goal = (n->diag || n->programming) ? MODE_FULL : MODE_NO;
    for (i = 0U; i < MODE_USERS; i++) {
        if (n->users[i] > goal) {
            goal = n->users[i];
        }
    }
    n->status.requested = goal;
    if (nm_keeps_network) {
        goal = MODE_FULL;
    }
    if (n->status.pending) {
        if (Mode_Due(now_ms, n->deadline_ms)) {
            n->status.result = MODE_TIMEOUT;
            n->status.actual = MODE_UNKNOWN;
            n->status.pending = false;
            n->blocked = true;
        }
        return;
    }
    if ((goal == n->status.actual) || (n->blocked && goal == n->status.target)) {
        return;
    }
    n->blocked = false;
    n->status.target = goal;
    /* 网号编码进事务号，使投错网络的确认也无法命中。 */
    n->status.id += MODE_NET_COUNT;
    if (n->status.id < MODE_NET_COUNT) {
        n->status.id = MODE_NET_COUNT;
    }
    n->status.id = (n->status.id & ~UINT32_C(1)) | net;
    n->status.pending = true;
    n->deadline_ms = now_ms + budget_ms;
    n->status.result = MODE_OK;
    Mode_Result accepted = submit(net, goal, n->status.id);
    if (n->status.pending && accepted != MODE_OK) {
        n->status.result = accepted;
        n->status.pending = false;
        n->blocked = true;
    }
}
Mode_Result ComM_Confirm(uint8_t net, uint32_t id, Mode_Level actual, Mode_Result result)
{
    ComM_Net *n;
    if ((submit == NULL) || (net >= MODE_NET_COUNT) || ((unsigned)actual > MODE_UNKNOWN)) {
        return MODE_INVALID;
    }
    n = &networks[net];
    if (!n->status.pending || id != n->status.id) {
        return MODE_INVALID;
    }
    n->status.pending = false;
    n->status.actual = actual;
    if (result == MODE_OK && actual != n->status.target) {
        result = MODE_FAILED;
    }
    n->status.result = result;
    n->blocked = result != MODE_OK;
    return MODE_OK;
}
Mode_Result ComM_Observe(uint8_t net, Mode_Level actual)
{
    if ((submit == NULL) || (net >= MODE_NET_COUNT) || ((unsigned)actual > MODE_UNKNOWN)) {
        return MODE_INVALID;
    }
    /* 异步实际模式变更优先于旧事务，迟到的确认不能覆盖新事实。 */
    networks[net].status.actual = actual;
    networks[net].status.pending = false;
    networks[net].status.result = (actual == MODE_UNKNOWN) ? MODE_FAILED : MODE_OK;
    networks[net].blocked = false;
    return MODE_OK;
}
const ComM_Status *ComM_GetStatus(uint8_t net)
{
    return ((submit != NULL) && (net < MODE_NET_COUNT)) ? &networks[net].status : NULL;
}
