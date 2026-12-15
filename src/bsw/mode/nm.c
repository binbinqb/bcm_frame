/**
 * @file nm.c
 * @brief CanNm 测试子集与主从 NM 后端
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#include "nm.h"
#include <string.h>
enum { NM_FRAME_BYTES = 8, NM_REPEAT_BIT = 1, NM_MASTER_HOLD = 1, NM_MASTER_RELEASE = 2 };
typedef struct {
    Nm_Config cfg;
    Nm_Status s;
    uint32_t stage_ms, peer_ms, send_ms, confirm_ms;
    bool peer_active, release_due, release_sent;
} Nm_Channel;
static Nm_Channel ch[MODE_NET_COUNT]; /**< 两个独立的协议上下文。 */
static Nm_Send transmit; /**< 由装配注入 CanIf 发送。 */
static void enter(Nm_Channel *n, Nm_State state, uint32_t now_ms)
{
    if (state == NM_SLEEP && n->s.result == MODE_BUSY) {
        n->s.result = MODE_OK;
    }
    n->s.state = state;
    n->stage_ms = now_ms;
    n->send_ms = now_ms;
}
Mode_Result Nm_Init(const Nm_Config cfg[MODE_NET_COUNT], Nm_Send send)
{
    uint8_t i;
    if (cfg == NULL || send == NULL || cfg[0].rx_pdu == cfg[1].rx_pdu ||
        cfg[0].tx_pdu == cfg[1].tx_pdu) {
        return MODE_INVALID;
    }
    for (i = 0; i < MODE_NET_COUNT; i++) {
        const Nm_Config *c = &cfg[i];
        if ((unsigned)c->protocol > NM_SIMPLE_SLAVE || !c->cycle_ms || !c->monitor_ms ||
            !c->prepare_ms || c->repeat_ms > INT32_MAX || c->cycle_ms > INT32_MAX ||
            c->monitor_ms > INT32_MAX || c->prepare_ms > INT32_MAX) {
            return MODE_INVALID;
        }
    }
    memset(ch, 0, sizeof(ch));
    transmit = send;
    for (i = 0; i < MODE_NET_COUNT; i++) {
        ch[i].cfg = cfg[i];
    }
    return MODE_OK;
}
Mode_Result Nm_PassiveStart(uint8_t net, uint32_t now_ms)
{
    Nm_Channel *n;
    if (net >= MODE_NET_COUNT || transmit == NULL) {
        return MODE_INVALID;
    }
    n = &ch[net];
    n->peer_active = true;
    n->peer_ms = now_ms;
    if (n->s.state == NM_SLEEP || n->s.state == NM_PREPARE) {
        enter(n, n->cfg.protocol == NM_CANNM ? NM_REPEAT : NM_NORMAL, now_ms);
    }
    return MODE_OK;
}
Mode_Result Nm_Request(uint8_t net, bool hold, uint32_t now_ms)
{
    Nm_Channel *n;
    if (net >= MODE_NET_COUNT || transmit == NULL) {
        return MODE_INVALID;
    }
    n = &ch[net];
    if (n->s.held == hold) {
        return MODE_OK;
    }
    n->s.held = hold;
    if (hold) {
        n->release_due = false;
        n->release_sent = false;
        enter(n, (n->cfg.protocol == NM_CANNM && n->s.state != NM_READY) ? NM_REPEAT : NM_NORMAL,
              now_ms);
    } else if (n->cfg.protocol == NM_SIMPLE_MASTER) {
        n->release_due = true;
        n->send_ms = now_ms;
    }
    return MODE_OK;
}
Mode_Result Nm_Receive(uint8_t pdu, const uint8_t *data, uint8_t len, uint32_t now_ms)
{
    uint8_t i;
    if (transmit == NULL || data == NULL || len != NM_FRAME_BYTES) {
        return MODE_INVALID;
    }
    for (i = 0; i < MODE_NET_COUNT; i++) {
        Nm_Channel *n = &ch[i];
        if (n->cfg.rx_pdu != pdu) {
            continue;
        }
        if (n->cfg.protocol == NM_SIMPLE_SLAVE) {
            if (data[0] != n->cfg.peer || (data[1] != NM_MASTER_HOLD && data[1] != NM_MASTER_RELEASE)) {
                return MODE_INVALID;
            }
            n->s.peer_lost = false;
            n->s.result = MODE_OK;
            if (data[1] == NM_MASTER_RELEASE) {
                n->peer_active = false;
                if (!n->s.held && n->s.state != NM_SLEEP && n->s.state != NM_PREPARE) {
                    enter(n, NM_PREPARE, now_ms);
                }
                return MODE_OK;
            }
        }
        if (n->cfg.protocol == NM_SIMPLE_MASTER) {
            return MODE_UNSUPPORTED;
        }
        if (Nm_PassiveStart(i, now_ms) != MODE_OK) {
            return MODE_FAILED;
        }
        if (n->cfg.protocol == NM_CANNM && (data[1] & NM_REPEAT_BIT) != 0U && n->s.state != NM_REPEAT) {
            enter(n, NM_REPEAT, now_ms);
        }
        return MODE_OK;
    }
    return MODE_INVALID;
}
Mode_Result Nm_TxConfirmation(uint8_t pdu, Mode_Result result)
{
    uint8_t i;
    for (i = 0; i < MODE_NET_COUNT; i++) {
        Nm_Channel *n = &ch[i];
        if (n->cfg.tx_pdu == pdu && n->s.waiting_tx) {
            n->s.waiting_tx = false;
            /* 迟到确认只解除该 PDU 的隔离，释放帧必须重新发送并按期确认。 */
            if (n->s.result == MODE_TIMEOUT) {
                return MODE_TIMEOUT;
            }
            n->s.result = result;
            if (result == MODE_OK && n->release_due && !n->s.held && n->release_sent) {
                n->release_due = false;
            }
            return MODE_OK;
        }
    }
    return MODE_INVALID;
}
static void tick(Nm_Channel *n, uint32_t now_ms)
{
    uint8_t data[NM_FRAME_BYTES] = {0};
    if (n->s.state == NM_SLEEP) {
        return;
    }
    if (n->peer_active && Mode_Due(now_ms, n->peer_ms + n->cfg.monitor_ms)) {
        n->peer_active = false;
        if (n->cfg.protocol == NM_SIMPLE_SLAVE) {
            n->s.peer_lost = true;
            n->s.result = MODE_TIMEOUT;
        }
    }
    if (n->s.waiting_tx && Mode_Due(now_ms, n->confirm_ms)) {
        n->s.result = MODE_TIMEOUT;
        return;
    }
    if (n->s.state == NM_REPEAT && Mode_Due(now_ms, n->stage_ms + n->cfg.repeat_ms)) {
        enter(n, n->s.held ? NM_NORMAL : NM_READY, now_ms);
    }
    if (n->s.state == NM_NORMAL && !n->s.held && !n->release_due && !n->s.peer_lost) {
        enter(n, NM_READY, now_ms);
    }
    if (n->s.state == NM_READY && !n->peer_active && !n->s.waiting_tx && !n->s.peer_lost &&
        Mode_Due(now_ms, n->stage_ms + n->cfg.monitor_ms)) {
        enter(n, NM_PREPARE, now_ms);
    }
    if (n->s.state == NM_PREPARE && !n->s.held && Mode_Due(now_ms, n->stage_ms + n->cfg.prepare_ms)) {
        enter(n, NM_SLEEP, now_ms);
    }
    if ((n->s.state == NM_REPEAT || n->s.state == NM_NORMAL) && n->cfg.protocol != NM_SIMPLE_SLAVE &&
        !n->s.waiting_tx && Mode_Due(now_ms, n->send_ms)) {
        data[0] = n->cfg.node;
        n->release_sent = n->release_due;
        if (n->cfg.protocol == NM_SIMPLE_MASTER) {
            data[1] = n->release_due ? NM_MASTER_RELEASE : NM_MASTER_HOLD;
        }
        n->s.result = transmit(n->cfg.tx_pdu, data);
        n->s.waiting_tx = n->s.result == MODE_OK;
        n->send_ms = now_ms + n->cfg.cycle_ms;
        n->confirm_ms = now_ms + n->cfg.monitor_ms;
    }
}
void Nm_MainFunction(uint32_t now_ms)
{
    uint8_t i;
    if (transmit != NULL) {
        for (i = 0; i < MODE_NET_COUNT; i++) {
            tick(&ch[i], now_ms);
        }
    }
}
const Nm_Status *Nm_GetStatus(uint8_t net)
{
    return (transmit != NULL && net < MODE_NET_COUNT) ? &ch[net].s : NULL;
}
