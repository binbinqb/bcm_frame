/**
 * @file    hal_power_cmd.c
 * @brief   低功耗调试命令 —— shell 里进 STOP 并用按键唤醒（P4）
 * @author  binbina
 * @version 1.0.1
 * @ingroup hal_power
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <string.h>

#include "hal_power.h"
#include "hal_port.h"
#include "hal_dio.h"
#include "hal_irq.h"
#include "hal_systick.h"
#include "sh.h"

#include "periph/cfg_power.h"

/** @brief 进休眠前显示唤醒源名（与 @ref hal_power_wake_src_t 对齐） */
static const char *const s_wake_name[] = {
    "PORTA", "PORTB", "PORTC", "PORTD", "PORTE",
    "RSTPIN", "RTC", "LPIT", "LPTMR", "CMP",
};

/**
 * @brief 唤醒源 → 可读名
 * @param w 唤醒源
 * @return 名字；NONE/越界返回 "NONE"
 */
static const char *wake_name(hal_power_wake_src_t w)
{
    if (((int)w < 0) || (w > HAL_POWER_WAKE_CMP)) {
        return "NONE";
    }
    return s_wake_name[(int)w];
}

/**
 * @brief 按 cfg_power 表配置全部唤醒引脚
 * @return 成功配置的条数
 * @note 同时清各脚的唤醒快照位（否则会读到上一轮的命中）。
 */
static int wake_arms_apply(void)
{
    uint32_t i;
    int      n = 0;

    for (i = 0U; i < CFG_POWER_WAKE_COUNT; i++) {
        hal_port_wake_clear(cfg_power_wakes[i].pin);
        if (hal_port_wake_enable(cfg_power_wakes[i].pin, cfg_power_wakes[i].edge) == HAL_OK) {
            n++;
        }
    }
    return n;
}

/** @brief 拆掉全部唤醒引脚配置（恢复"平时不使能唤醒中断"的状态） */
static void wake_arms_release(void)
{
    uint32_t i;

    for (i = 0U; i < CFG_POWER_WAKE_COUNT; i++) {
        (void)hal_port_wake_disable(cfg_power_wakes[i].pin);
    }
}

/**
 * @brief 拼接"本轮命中的唤醒键名"到缓冲（可读报告用）
 * @param buf 输出缓冲
 * @param n 缓冲长度
 * @note 命中多个时用 '+' 连接（理论上按键有抖动，实际多为 1 个）。
 */
static void hits_to_str(char *buf, uint32_t n)
{
    uint32_t i;
    uint32_t used = 0U;

    if ((buf == NULL) || (n == 0U)) {
        return;
    }
    buf[0] = '\0';
    for (i = 0U; i < CFG_POWER_WAKE_COUNT; i++) {
        if (hal_port_wake_is_pending(cfg_power_wakes[i].pin)) {
            const char *nm = cfg_power_wakes[i].name;
            uint32_t    l  = (uint32_t)strlen(nm);

            if ((used + l + 2U) >= n) {
                break;
            }
            if (used != 0U) {
                buf[used++] = '+';
            }
            (void)memcpy(&buf[used], nm, l);
            used += l;
            buf[used] = '\0';
        }
    }
    if (used == 0U) {
        (void)memcpy(buf, "none", 5U);
    }
}

/** @brief 把 shell 的 TX 环排空 */
static void tx_flush(void)
{
    uint32_t guard = 0U;

    while ((hal_sh_tx_backlog() != 0U) && (guard < 64U)) {
        hal_sh_tx_drain();
        guard++;
    }
}

/**
 * @brief `sleep info` —— 只读 PMC 状态（不进入低功耗）
 * @return 0
 * @note 用于判据里的"进之前"基线：确认 `STOP_ST_FLG` 已被清、唤醒源为空。
 */
static int sleep_info(void)
{
    if (hal_power_init() != HAL_OK) {
        hal_sh_print("[lp] info: hal_power_init failed\r\n");
        return (int)HAL_ERR_HARDWARE;
    }
    hal_sh_print("[lp] info: wksrc=0x%08X wake=%s stop_flag=%u stby_flag=%u\r\n",
                 (unsigned)hal_power_wksrc_raw(),
                 wake_name(hal_power_wake_source()),
                 (unsigned)(hal_power_entered_stop() ? 1U : 0U),
                 (unsigned)(hal_power_entered_standby() ? 1U : 0U));
    return 0;
}

/** @brief `sleep arm` —— 武装唤醒脚但不进睡眠（诊断用） */
static int sleep_arm(void)
{
    uint32_t i;
    uint8_t  irq_cfg = 0U;
    int      n;
    int      lvl;

    if (hal_power_init() != HAL_OK) {
        hal_sh_print("[lp] arm: hal_power_init failed\r\n");
        return (int)HAL_ERR_HARDWARE;
    }

    n = wake_arms_apply();
    hal_sh_print("[lp] arm: n=%d/%d (未睡)\r\n", n, (int)CFG_POWER_WAKE_COUNT);

    for (i = 0U; i < CFG_POWER_WAKE_COUNT; i++) {
        {
            bool level;
            lvl = (hal_dio_read((HalDio_HandleType)cfg_power_wakes[i].pin, &level) == HAL_OK) ? (level ? 1 : 0) : -1;
        }
        if (hal_port_wake_int_cfg(cfg_power_wakes[i].pin, &irq_cfg) == HAL_OK) {
            hal_sh_print("[lp]   %s irq_cfg=0x%X lvl=%d %s\r\n",
                         cfg_power_wakes[i].name, (unsigned)irq_cfg, lvl,
                         (irq_cfg == 0x0AU) ? "OK(下降沿中断)" : "★异常(期望0xA)");
        } else {
            hal_sh_print("[lp]   %s lvl=%d irq_cfg 读回失败\r\n",
                         cfg_power_wakes[i].name, lvl);
        }
    }
    hal_sh_print("[lp] 请按 BTN1/2/3，然后敲 `sleep isf`\r\n");
    return 0;
}

/**
 * @brief `sleep isf` —— 读各唤醒脚的原始 ISF 与 ISR 快照（诊断用）
 * @note 必须在 `sleep arm` 之后用（`ISF` 是"自上次清除以来"的累积，未武装时恒 0）。
 */
static int sleep_isf(void)
{
    uint32_t i;
    bool     isf = false;

    for (i = 0U; i < CFG_POWER_WAKE_COUNT; i++) {
        if (hal_port_wake_irq_flag(cfg_power_wakes[i].pin, &isf) == HAL_OK) {
            hal_sh_print("[lp]   %s ISF=%d hit=%d\r\n",
                         cfg_power_wakes[i].name, isf ? 1 : 0,
                         hal_port_wake_is_pending(cfg_power_wakes[i].pin) ? 1 : 0);
        } else {
            hal_sh_print("[lp]   %s ISF 读失败\r\n", cfg_power_wakes[i].name);
        }
    }
    hal_sh_print("[lp] ISF=1 ⇒ 硬件看到边沿; hit=1 ⇒ ISR 跑到过。"
                 "★ ISF=1 但 hit=0 不是故障: ISR 执行完会**关掉 PORTA 中断线**"
                 "(一次性唤醒语义, 防中断风暴) ⇒ 首个按键唤醒之后的按键只置 ISF、不再进 ISR\r\n");
    return 0;
}

/**
 * @brief `sleep` 命令入口（sleep | sleep info）
 * @param argc 参数个数
 * @param argv 参数数组
 * @return 0=成功；负值为错误码（@ref hal_status_t 语义）
 */
static int cmd_sleep(int argc, char *argv[])
{
    hal_power_wake_src_t wake;
    uint32_t             t0;
    uint32_t             t1;
    uint32_t             wksrc;
    uint32_t             i;
    uint8_t              irq_cfg = 0U;
    int                  n_arms  = 0;
    const char          *via     = "";
    char                 hits[48];

    if (argc >= 2) {
        if (strcmp(argv[1], "info") == 0) {
            return sleep_info();
        }
        if (strcmp(argv[1], "clear") == 0) {
            (void)hal_power_init();
            hal_power_mode_history_clear();
            hal_power_wake_clear();
            hal_sh_print("[lp] cleared: mode-history + wake-flags\r\n");
            return 0;
        }
        if (strcmp(argv[1], "arm") == 0) {
            return sleep_arm();
        }
        if (strcmp(argv[1], "isf") == 0) {
            return sleep_isf();
        }
        if (strcmp(argv[1], "standby") == 0) {
            /* 明确拒绝并说明原因，而不是"进去出不来"（见 hal_power.h 的 STANDBY_OFF） */
            hal_sh_print("[lp] standby NOT enabled (CFG_POWER_STANDBY_ENABLED=%d):"
                         " SDK 进 STANDBY 会关 PLL/SOSC, 唤醒后时钟需重建 —— 属 B9c 课题\r\n",
                         (int)CFG_POWER_STANDBY_ENABLED);
            return (int)HAL_ERR_NOT_SUPPORTED;
        }
        hal_sh_print("usage: sleep [info]\r\n");
        return (int)HAL_ERR_PARAM;
    }

    if (hal_power_init() != HAL_OK) {
        hal_sh_print("[lp] hal_power_init failed\r\n");
        return (int)HAL_ERR_HARDWARE;
    }

    n_arms = wake_arms_apply();
    hal_power_mode_history_clear();      /* 让 STOP_ST_FLG 只反映本轮 */

    wksrc = hal_power_wksrc_raw();
    t0    = hal_systick_ms();
    hal_sh_print("[lp] enter STOP: wksrc_before=0x%X arms=%d/%d"
                 " (all irq muted except PORTA)\r\n",
                 (unsigned)wksrc, n_arms, (int)CFG_POWER_WAKE_COUNT);

    for (i = 0U; i < CFG_POWER_WAKE_COUNT; i++) {
        if (hal_port_wake_int_cfg(cfg_power_wakes[i].pin, &irq_cfg) == HAL_OK) {
            hal_sh_print("[lp]   arm %s irq_cfg=0x%X %s\r\n",
                         cfg_power_wakes[i].name, (unsigned)irq_cfg,
                         (irq_cfg == 0x0AU) ? "OK(下降沿中断)" : "★异常");
        } else {
            hal_sh_print("[lp]   arm %s 读回失败\r\n", cfg_power_wakes[i].name);
        }
    }
    tx_flush();          /* ★ 必须在睡下之前送出去，否则要等到唤醒后才显示 */

    hal_systick_irq_suspend();          /* 1 kHz tick: 关 TICKINT **并清 PENDST** */
    hal_irq_suspend_all_except(HAL_IRQ_PORTA);   /* 其余全关（含 CAN / UART2）*/

    if (hal_power_enter(HAL_POWER_MODE_STOP) != HAL_OK) {
        hal_sh_print("[lp] enter failed\r\n");
    }
    t1 = hal_systick_ms();

    hal_irq_restore_all();
    hal_systick_irq_resume();

    wake  = hal_power_wake_source();
    wksrc = hal_power_wksrc_raw();
    hits_to_str(hits, (uint32_t)sizeof(hits));

    if ((wake == HAL_POWER_WAKE_NONE) && (hits[0] != '\0')) {
        wake = HAL_POWER_WAKE_PORTA;
        via  = " by ISF";
    } else {
        via  = "";
    }

    hal_sh_print("[lp] resumed: wake=%s(%d)%s wksrc=0x%X stop=%u stby=%u"
                 " tick_gap=%ums hits=%s\r\n",
                 wake_name(wake), (int)wake, via, (unsigned)wksrc,
                 (unsigned)(hal_power_entered_stop() ? 1U : 0U),
                 (unsigned)(hal_power_entered_standby() ? 1U : 0U),
                 (unsigned)(t1 - t0), hits);

    wake_arms_release();
    return 0;
}

HAL_SH_EXPORT_CMD(sleep, cmd_sleep,
                  "sleep [info|clear|arm|isf|standby] -- 进 STOP 低功耗(无参); arm/isf 为\"不进睡眠\"的诊断档");
