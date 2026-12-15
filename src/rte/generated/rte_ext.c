/**
 * @file rte_ext.c
 * @brief 端口读写包装与字段分发（生成物）
 *
 * @details 生成物，勿手改。由 scripts/gen_rte.py 从 sig-model.json + ports json 生成；
 *          重新生成必须逐字节一致（--check 门禁）。
 *
 * @author  binbina
 *
 * @ingroup cfg_rte
 */

#include "rte_ext.h"
#include "sig.h"        /* Sig_PhysMilli / Sig_PhysToRaw：唯一换算实现 */
#include "cfg_sig.h"

/* ── runnable 前向声明（实现由业务提供；这里不 include 业务头）── */
extern void body_run(void);

/* ── 字段取值（raw）：只在这里出现 codec 字段名 ── */
Rte_StatusType rte_ext_fetch(uint16_t port, const cfg_sig_frame_u *frame, int32_t *value)
{
    int32_t v;
    if ((frame == (const cfg_sig_frame_u *)0) || (value == (int32_t *)0)) {
        return RTE_E_PARAM;
    }
    switch (port) {
    case CFG_RTE_PORT_BENCH_MODE:   /* bench_mode (rx) */
        v = (int32_t)frame->bench_status.sig_le_enum;
        *value = v;
        return RTE_OK;
    case CFG_RTE_PORT_BENCH_U16:   /* bench_u16 (rx) */
        v = (int32_t)frame->bench_status.sig_be_u16;
        if (Sig_PhysMilli(2U, v, value) != HAL_OK) { return RTE_E_RANGE; }
        return RTE_OK;
    case CFG_RTE_PORT_CMD_MODE:   /* cmd_mode (tx) */
        v = (int32_t)frame->bench_cmd.cmd_enum;
        *value = v;
        return RTE_OK;
    case CFG_RTE_PORT_CMD_SCALED:   /* cmd_scaled (tx) */
        v = (int32_t)frame->bench_cmd.cmd_scaled;
        if (Sig_PhysMilli(7U, v, value) != HAL_OK) { return RTE_E_RANGE; }
        return RTE_OK;
    default:
        return RTE_E_PARAM;
    }
}

/* ── 值校验（L1：写接口当场拒绝，不进入候选）── */
Rte_StatusType rte_ext_check(uint16_t port, int32_t value)
{
    switch (port) {
    case CFG_RTE_PORT_CMD_MODE:   /* cmd_mode */
    {
        if ((value < 0) || (value > 15)) { return RTE_E_RANGE; }
        if (!((value == 0) || (value == 1) || (value == 2) || (value == 3))) { return RTE_E_RANGE; }  /* 未定义枚举码不许上总线 */
        return RTE_OK;
    }
    case CFG_RTE_PORT_CMD_SCALED:   /* cmd_scaled */
    {
        int32_t raw;
        if (Sig_PhysToRaw(7U, value, &raw) != HAL_OK) {
            return RTE_E_NOT_REPRESENTABLE;   /* 除不尽：不猜、不四舍五入 */
        }
        if ((raw < 0) || (raw > 255)) { return RTE_E_RANGE; }
        return RTE_OK;
    }
    case CFG_RTE_PORT_LOCAL_LED_R:   /* local_led_r */
    {
        if ((value != 0) && (value != 1)) { return RTE_E_RANGE; }
        return RTE_OK;
    }
    case CFG_RTE_PORT_LOCAL_LED_G:   /* local_led_g */
    {
        if ((value != 0) && (value != 1)) { return RTE_E_RANGE; }
        return RTE_OK;
    }
    case CFG_RTE_PORT_LOCAL_LED_B:   /* local_led_b */
    {
        if ((value != 0) && (value != 1)) { return RTE_E_RANGE; }
        return RTE_OK;
    }
    default:
        return RTE_E_PARAM;
    }
}

/* ── 值落到帧（提交器用；先换算再赋值）── */
Rte_StatusType rte_ext_apply(uint16_t port, cfg_sig_frame_u *frame, int32_t value)
{
    if (frame == (cfg_sig_frame_u *)0) { return RTE_E_PARAM; }
    switch (port) {
    case CFG_RTE_PORT_CMD_MODE:   /* cmd_mode */
    {
        int32_t raw = value;
        if ((raw < 0) || (raw > 15)) { return RTE_E_RANGE; }
        if (!((raw == 0) || (raw == 1) || (raw == 2) || (raw == 3))) { return RTE_E_RANGE; }
        frame->bench_cmd.cmd_enum = (uint8_t)raw;
        return RTE_OK;
    }
    case CFG_RTE_PORT_CMD_SCALED:   /* cmd_scaled */
    {
        int32_t raw;
        if (Sig_PhysToRaw(7U, value, &raw) != HAL_OK) {
            return RTE_E_NOT_REPRESENTABLE;
        }
        if ((raw < 0) || (raw > 255)) { return RTE_E_RANGE; }
        frame->bench_cmd.cmd_scaled = (uint8_t)raw;
        return RTE_OK;
    }
    case CFG_RTE_PORT_LOCAL_LED_R:   /* local_led_r（本地输出不走整帧）*/
        return RTE_E_NOT_SUPPORTED;
    case CFG_RTE_PORT_LOCAL_LED_G:   /* local_led_g（本地输出不走整帧）*/
        return RTE_E_NOT_SUPPORTED;
    case CFG_RTE_PORT_LOCAL_LED_B:   /* local_led_b（本地输出不走整帧）*/
        return RTE_E_NOT_SUPPORTED;
    default:
        return RTE_E_PARAM;
    }
}

/* ── 业务端口包装 ── */
Rte_StatusType Rte_Read_BenchMode(int32_t *value, Rte_MetaType *meta)
{
    const cfg_sig_frame_u *f;
    Rte_MetaType m;
    int32_t v;
    Rte_StatusType st = Rte_SnapshotOf(CFG_RTE_PORT_BENCH_MODE, &f, &m);
    if (st != RTE_OK) { return st; }   /* 采集失败：不改调用方输出 */
    st = rte_ext_fetch(CFG_RTE_PORT_BENCH_MODE, f, &v);
    if (st != RTE_OK) { return st; }
    if (value != (int32_t *)0) { *value = v; }
    if (meta != (Rte_MetaType *)0) { *meta = m; }
    return RTE_OK;
}

Rte_StatusType Rte_Read_BenchU16(int32_t *value, Rte_MetaType *meta)
{
    const cfg_sig_frame_u *f;
    Rte_MetaType m;
    int32_t v;
    Rte_StatusType st = Rte_SnapshotOf(CFG_RTE_PORT_BENCH_U16, &f, &m);
    if (st != RTE_OK) { return st; }   /* 采集失败：不改调用方输出 */
    st = rte_ext_fetch(CFG_RTE_PORT_BENCH_U16, f, &v);
    if (st != RTE_OK) { return st; }
    if (value != (int32_t *)0) { *value = v; }
    if (meta != (Rte_MetaType *)0) { *meta = m; }
    return RTE_OK;
}

Rte_StatusType Rte_Write_CmdMode(int32_t value, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_CMD_MODE, value, (uint8_t)RTE_WRITER_APP, 0U, ticket);
}

Rte_StatusType Rte_Override_CmdMode(int32_t value, uint32_t lease_ms, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_CMD_MODE, value, (uint8_t)RTE_WRITER_OVERRIDE, lease_ms, ticket);
}

Rte_StatusType Rte_Write_CmdScaled(int32_t value, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_CMD_SCALED, value, (uint8_t)RTE_WRITER_APP, 0U, ticket);
}

Rte_StatusType Rte_Read_LocalKey1(int32_t *value, Rte_MetaType *meta)
{
    /* 本地端口没有"帧"：读的是任务快照里的标量（T29a §3.2） */
    return Rte_LocalRead(CFG_RTE_PORT_LOCAL_KEY1, value, meta);
}

Rte_StatusType Rte_Read_LocalKey2(int32_t *value, Rte_MetaType *meta)
{
    /* 本地端口没有"帧"：读的是任务快照里的标量（T29a §3.2） */
    return Rte_LocalRead(CFG_RTE_PORT_LOCAL_KEY2, value, meta);
}

Rte_StatusType Rte_Read_LocalKey3(int32_t *value, Rte_MetaType *meta)
{
    /* 本地端口没有"帧"：读的是任务快照里的标量（T29a §3.2） */
    return Rte_LocalRead(CFG_RTE_PORT_LOCAL_KEY3, value, meta);
}

Rte_StatusType Rte_Read_LocalPoti(int32_t *value, Rte_MetaType *meta)
{
    /* 本地端口没有"帧"：读的是任务快照里的标量（T29a §3.2） */
    return Rte_LocalRead(CFG_RTE_PORT_LOCAL_POTI, value, meta);
}

Rte_StatusType Rte_Write_LocalLedR(int32_t value, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_LOCAL_LED_R, value, (uint8_t)RTE_WRITER_APP, 0U, ticket);
}

Rte_StatusType Rte_Override_LocalLedR(int32_t value, uint32_t lease_ms, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_LOCAL_LED_R, value, (uint8_t)RTE_WRITER_OVERRIDE, lease_ms, ticket);
}

/* 解除保护闭锁（业务按 recovery_policy 决定何时调） */
Rte_StatusType Rte_Reauthorize_LocalLedR(void)
{
    return Rte_ReauthorizeOutput(CFG_RTE_PORT_LOCAL_LED_R);
}

Rte_StatusType Rte_Write_LocalLedG(int32_t value, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_LOCAL_LED_G, value, (uint8_t)RTE_WRITER_APP, 0U, ticket);
}

Rte_StatusType Rte_Override_LocalLedG(int32_t value, uint32_t lease_ms, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_LOCAL_LED_G, value, (uint8_t)RTE_WRITER_OVERRIDE, lease_ms, ticket);
}

/* 解除保护闭锁（业务按 recovery_policy 决定何时调） */
Rte_StatusType Rte_Reauthorize_LocalLedG(void)
{
    return Rte_ReauthorizeOutput(CFG_RTE_PORT_LOCAL_LED_G);
}

Rte_StatusType Rte_Write_LocalLedB(int32_t value, Rte_TicketType *ticket)
{
    return Rte_WritePort(CFG_RTE_PORT_LOCAL_LED_B, value, (uint8_t)RTE_WRITER_APP, 0U, ticket);
}

/* 解除保护闭锁（业务按 recovery_policy 决定何时调） */
Rte_StatusType Rte_Reauthorize_LocalLedB(void)
{
    return Rte_ReauthorizeOutput(CFG_RTE_PORT_LOCAL_LED_B);
}

/* ── 任务入口 ── */
void rte_task_body(void)
{
    Rte_StatusType st = Rte_TaskBegin(CFG_RTE_TASK_BODY);

    /* 采集失败就不跑 runnable（避免用混合快照做决策），但**必须**配对 End：
     * 漏掉 End 会把 active 卡住，下一轮 Begin 直接 E_CONTEXT。 */
    if (st == RTE_OK) {
        body_run();
    }
    (void)Rte_TaskEnd(CFG_RTE_TASK_BODY);
}
