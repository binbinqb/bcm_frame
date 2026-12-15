/**
 * @file bswm.c
 * @brief 真实通信和生命周期模块的有界协调
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#include "bswm.h"
static BswM_Ports actions; /**< 动作返回成功才更新缓存。 */
static Mode_Level applied[MODE_NET_COUNT]; /**< 仅表达组开关，不代表总线模式。 */
static bool running, perm_known, last_diag, last_prog; /**< 避免递归和重复动作。 */
Mode_Result BswM_Init(const BswM_Ports *p)
{
    uint8_t i;
    if (!p || !p->group || !p->permit) {
        return MODE_INVALID;
    }
    actions = *p;
    running = false;
    perm_known = false;
    for (i = 0; i < MODE_NET_COUNT; i++) {
        applied[i] = MODE_UNKNOWN;
    }
    return MODE_OK;
}
typedef struct {
    Mode_Level group[MODE_NET_COUNT]; /**< 已确认的组目标。 */
    bool diagnostic; /**< 允许诊断服务。 */
    bool programming; /**< 允许编程服务。 */
    bool power_down; /**< 本轮可以推进下电准备。 */
} BswM_Plan;

static Mode_Result update_networks(uint32_t now_ms, const BswM_Input *in)
{
    uint8_t net;
    for (net = 0U; net < MODE_NET_COUNT; net++) {
        bool program = in->programming && net == in->service_net;
        Mode_Result result = ComM_SetProgramming(net, program);
        if (result != MODE_OK) {
            return result;
        }
        ComM_MainFunction(net, now_ms, Nm_GetStatus(net)->state != NM_SLEEP);
        result = Nm_Request(net, ComM_GetStatus(net)->requested == MODE_FULL, now_ms);
        if (result != MODE_OK) {
            return result;
        }
    }
    Nm_MainFunction(now_ms);
    return MODE_OK;
}

static BswM_Plan plan_actions(const BswM_Input *in)
{
    BswM_Plan plan = {
        .group = {MODE_NO, MODE_NO},
        .diagnostic = false,
        .programming = false,
        .power_down = false,
    };
    uint8_t net;
    EcuM_State state = EcuM_GetStatus()->state;
    bool running_ecu = state == ECU_RUN || state == ECU_PREPARE;
    plan.power_down = in->outputs_ready && !in->programming;
    for (net = 0U; net < MODE_NET_COUNT; net++) {
        const ComM_Status *comm = ComM_GetStatus(net);
        const Nm_Status *nm = Nm_GetStatus(net);
        bool confirmed = !comm->pending && comm->result == MODE_OK && comm->actual != MODE_UNKNOWN;
        plan.group[net] = (confirmed && running_ecu) ? comm->actual : MODE_NO;
        if (!confirmed || comm->actual != MODE_NO || comm->requested != MODE_NO ||
            nm->state != NM_SLEEP || nm->waiting_tx || nm->peer_lost || nm->result != MODE_OK) {
            plan.power_down = false;
        }
        if (net == in->service_net && plan.group[net] == MODE_FULL) {
            plan.diagnostic = in->diagnostic && comm->diagnostic_held;
            plan.programming = in->programming;
        }
    }
    return plan;
}

static Mode_Result apply_actions(const BswM_Plan *plan)
{
    uint8_t net;
    Mode_Result result = MODE_OK;
    for (net = 0U; net < MODE_NET_COUNT; net++) {
        Mode_Level group = plan->group[net];
        if (applied[net] != group) {
            Mode_Result action = actions.group(net, group == MODE_FULL, group != MODE_NO);
            if (action != MODE_OK) {
                result = action;
                applied[net] = MODE_UNKNOWN;
            } else {
                applied[net] = group;
            }
        }
    }
    bool diag = plan->diagnostic && result == MODE_OK;
    bool prog = plan->programming && result == MODE_OK;
    if (!perm_known || diag != last_diag || prog != last_prog) {
        Mode_Result action = actions.permit(diag, prog);
        perm_known = action == MODE_OK;
        if (perm_known) {
            last_diag = diag;
            last_prog = prog;
        } else {
            result = action;
        }
    }
    return result;
}

Mode_Result BswM_MainFunction(uint32_t now_ms, const BswM_Input *in)
{
    Mode_Result result;
    BswM_Input facts;
    BswM_Plan plan = {
        .group = {MODE_NO, MODE_NO},
        .diagnostic = false,
        .programming = false,
        .power_down = false,
    };
    if (!in || in->service_net >= MODE_NET_COUNT || !actions.group || !ComM_GetStatus(0U) ||
        !Nm_GetStatus(0U) || !EcuM_GetStatus()) {
        return MODE_INVALID;
    }
    if (running) {
        return MODE_BUSY;
    }
    running = true;
    facts = *in;
    result = update_networks(now_ms, &facts);
    if (result == MODE_OK) {
        plan = plan_actions(&facts);
        result = apply_actions(&plan);
    }
    EcuM_MainFunction(now_ms, plan.power_down && result == MODE_OK);
    running = false;
    return result;
}
