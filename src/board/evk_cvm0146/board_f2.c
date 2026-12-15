/**
 * @file board_f2.c
 * @brief EVK 双网络测试协议装配。
 * @details 未提供的模式反馈、唤醒与休眠能力始终显式拒绝。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|双网测试配置|
 */
#include "board_f2.h"
#include "f2.h"
#include "cansm.h"
#include "hal_can.h"
#include "hal_systick.h"
#include "autoconf.h"
#if defined(CONFIG_SHELL)
#include "sh.h"
#include <string.h>
#endif

/* ── CanSM 的 HAL 接缝 ─────────────────────────────────────────
 * 三个端口都是纯转发：`CanSm_Ports` 用 int 而不是 hal_status_t，
 * 是为了让主机测试只桩这几个函数、不必链接整个 HAL。 */
static int CansmStart(uint8_t controller)
{
    return (int)hal_can_start_ch(controller);
}

static int CansmStop(uint8_t controller)
{
    return (int)hal_can_stop_ch(controller);
}

static int CansmListenOnly(uint8_t controller, bool enable)
{
    /* 注意：CVM0146 实测**不支持** CTRL1[LOM]——写入后立即回读恒为 0
     * （J-Link 直写 0x40038004 也复现），所以这里在板上必然返回 HAL_ERR_HARDWARE，
     * CanSM 会如实报 MODE_FAILED / actual=UNKNOWN，不会假装切成了 SILENT。
     * 接口保留：换一颗支持 listen-only 的控制器时无需改动。 */
    return (int)hal_can_set_listen_only_ch(controller, enable);
}

static int CansmErrorState(uint8_t controller, uint8_t *state)
{
    hal_can_t *bus = hal_can_get_ch(controller);

    if ((bus == NULL) || (state == NULL)) {
        return -1;
    }
    *state = (uint8_t)hal_can_get_error_state(bus);
    return 0;
}

static const CanSm_Ports cansm_ports = {
    .start = CansmStart,
    .stop = CansmStop,
    .listen_only = CansmListenOnly,
    .error_state = CansmErrorState,
    .confirm = ComM_Confirm,
    .observe = ComM_Observe,
};

/* 两网各自退避：一网反复掉总线不该拖慢另一网的恢复节奏。 */
static const CanSm_Config cansm_cfg[MODE_NET_COUNT] = {
    {.controller = 0U, .backoff_ms = 100U, .backoff_max_ms = 2000U, .max_restarts = 3U},
    {.controller = 1U, .backoff_ms = 100U, .backoff_max_ms = 2000U, .max_restarts = 3U},
};

/* ── 电源与许可：仍然诚实拒绝 ─────────────────────────────────
 * 这两组能力在 EVK 上没有对应硬件/消费者，按要求返回 UNSUPPORTED，
 * 不因为"CanSM 通了"就顺手把它们改成成功。 */

static EcuM_Wake TakeWake(void)
{
    const EcuM_Wake empty = {0U, 0U};
    return empty;
}

static Mode_Result ValidateWake(uint8_t source)
{
    (void)source;
    return MODE_UNSUPPORTED;
}

static Mode_Result PreparePower(uint32_t transaction, EcuM_Target target)
{
    (void)transaction;
    (void)target;
    return MODE_UNSUPPORTED;
}

static Mode_Result ReadyPower(uint32_t transaction)
{
    (void)transaction;
    return MODE_UNSUPPORTED;
}

static Mode_Result CommitPower(uint32_t transaction, uint32_t epoch, EcuM_Target target)
{
    (void)epoch;
    return PreparePower(transaction, target);
}

static void AbortPower(uint32_t transaction)
{
    (void)transaction;
}

static Mode_Result PermitServices(bool diagnostic, bool programming)
{
    /* 当前测试工程未接入服务许可消费者，禁止声称动作已完成。 */
    (void)diagnostic;
    (void)programming;
    return MODE_UNSUPPORTED;
}

/** @brief 双端测试配置，产品参数待冻结。
 *  @note 全部字段命名初始化：`Nm_Config` 有 9 个字段、`EcuM_Ports` 有 6 个函数指针，
 *        位置初始化一旦有人在中途插字段，错位不会报错——只会静默把参数配反。 */
static const F2_Config config = {
    .request_mode = CanSm_Request,
    .confirm_ms = 100U,
    .prepare_ms = 500U,
    .validate_ms = 100U,
    .nm = {
        {
            .protocol = NM_CANNM,
            .rx_pdu = 4U,
            .tx_pdu = 10U,
            .node = 1U,
            .peer = 2U,
            .cycle_ms = 100U,
            .repeat_ms = 500U,
            .monitor_ms = 1000U,
            .prepare_ms = 500U,
        },
        {
            .protocol = NM_SIMPLE_SLAVE,
            .rx_pdu = 5U,
            .tx_pdu = 11U,
            .node = 1U,
            .peer = 2U,
            .cycle_ms = 100U,
            .repeat_ms = 500U,
            .monitor_ms = 1000U,
            .prepare_ms = 500U,
        },
    },
    .power = {
        .take = TakeWake,
        .validate = ValidateWake,
        .prepare = PreparePower,
        .ready = ReadyPower,
        .commit = CommitPower,
        .abort = AbortPower,
    },
    .group = {0U, 1U},
    .permit = PermitServices,
};

static Mode_Result last_result; /**< 前台调度结果，供台架读取。 */

hal_status_t BoardF2_Init(void)
{
    /* CanSM 必须先于 F2：F2_Init 会把 CanSm_Request 注册成 ComM 的发送端口，
     * 而 ComM 第一次请求就可能发生——此时 CanSM 若未 Init，会回 MODE_BUSY
     * 并被 ComM 记成 blocked，表现为"网络永远起不来、且看不出为什么"。 */
    if (CanSm_Init(cansm_cfg, &cansm_ports) != MODE_OK) {
        return HAL_ERR_PARAM;
    }
    return F2_Init(&config) == MODE_OK ? HAL_OK : HAL_ERR_PARAM;
}

void BoardF2_Run(void)
{
    uint32_t now_ms = hal_systick_ms();
    static const BswM_Input input = {false, false, false, 0U};

    /* 先观测总线事实再求值规则：BswM 读的是 ComM 的 actual，
     * 而 actual 可能刚被 CanSM 的 Bus-Off 上报改掉。 */
    CanSm_MainFunction(now_ms);
    last_result = F2_Run(now_ms, &input);
}

#if defined(CONFIG_SHELL)
static int BoardF2_Command(int argc, char *argv[])
{
    uint8_t net;
    if (argc == 1) {
        for (net = 0U; net < MODE_NET_COUNT; net++) {
            const ComM_Status *comm = ComM_GetStatus(net);
            const Nm_Status *nm = Nm_GetStatus(net);
            const CanSm_Status *sm = CanSm_GetStatus(net);
            if ((comm == NULL) || (nm == NULL) || (sm == NULL)) {
                return -1;
            }
            hal_sh_print("net=%u request=%u actual=%u result=%u nm=%u action=%u\r\n", (unsigned int)net,
                         (unsigned int)comm->requested, (unsigned int)comm->actual,
                         (unsigned int)comm->result, (unsigned int)nm->state, (unsigned int)last_result);
            /* Bus-Off 在台架上只能从这行看出来：err 0=ACTIVE 1=PASSIVE 2=BUSOFF 255=读不到，
             * deg=已降级，restarts=本轮已重启次数（达到配置上限后不再重试）。 */
            hal_sh_print("      cansm: err=%u deg=%u restarts=%u result=%u\r\n",
                         (unsigned int)sm->last_error, (unsigned int)sm->degraded,
                         (unsigned int)sm->restarts, (unsigned int)sm->result);
        }
        return 0;
    }
    if ((argc != 3) || ((strcmp(argv[1], "0") != 0) && (strcmp(argv[1], "1") != 0))) {
        return -1;
    }
    net = (uint8_t)(argv[1][0] - '0');
    if (strcmp(argv[2], "lease") == 0) {
        return (int)ComM_HoldDiagnostic(net, hal_systick_ms(), 1000U);
    }
    if (strcmp(argv[2], "full") == 0) {
        return (int)ComM_Request(net, 0U, MODE_FULL);
    }
    if (strcmp(argv[2], "silent") == 0) {
        return (int)ComM_Request(net, 0U, MODE_SILENT);
    }
    if (strcmp(argv[2], "release") == 0) {
        return (int)ComM_Request(net, 0U, MODE_NO);
    }
    return -1;
}
HAL_SH_EXPORT_CMD(f2, BoardF2_Command, "f2 [0|1 full|silent|release|lease]");
#endif
