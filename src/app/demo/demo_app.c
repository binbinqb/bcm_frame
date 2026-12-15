/**
 * @file    demo_app.c
 * @brief   台架演示 SWC：业务只通过 RTE 端口访问数据（网络 + 本地）
 *
 * @details 本文件的**唯一目的**是证明分层成立：它只 include `rte_ext.h`，
 *          **不碰** `sig.h` / `com.h` / `iohwab.h` / codec / `hal_dio.h`。
 *          想验证"业务看不见协议与引脚"，看这个文件的 include 列表就够了。
 *
 * @section DEMO_PATHS 四条路径（T29a §7.3）
 *          | 路径 | 行为 | 验的是什么 |
 *          |---|---|---|
 *          | 本地入 → 本地出 | `LocalKey1` 按下 → `LocalLedR` 亮 | 采样→去抖→极性→意图→仲裁→执行 全链 |
 *          | 本地入 → CAN 出 | `LocalKey2` 按下 → `CmdMode=Start`，松开 → `Stop` | 本地 BOOL 映射成网络枚举 |
 *          | CAN 入 → 本地出 | `bench_mode == On` → `LocalLedG` 亮 | 网络枚举驱动本地输出 |
 *          | 模拟入 → 本地出 | `LocalPoti > 2.5 V` → `LocalLedB` 亮 | ADC 标定 + 阈值判定 |
 *
 * @section DEMO_HYST 阈值为什么要留注释
 *          功能规范对"模拟量判成开关状态"要求"另配阈值和迟滞"（母文档 §2）。
 *          这里为了演示只做了**单阈值**，没有迟滞 —— 所以电位计停在 2.5 V 附近时
 *          蓝灯会抖。**这是 demo 的简化，不能当产品实现**（T29b 补迟滞与滤波）。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @ingroup app_demo
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：CAN 枚举 → CAN 枚举的回环样例 |
 * | V1.1.0 | 2026-10-29 | binbina | T29a：加本地 I/O 四条路径（按键→LED、按键→CAN、CAN→LED、ADC 阈值→LED）；仍只 include rte_ext.h |
 */

#include <stdint.h>

#include "rte_ext.h"

/** @brief 上一次处理过的接收序号（0 表示还没建立基线） */
static uint32_t s_last_seq;
/** @brief 是否已建立基线 */
static uint8_t  s_ready;
/** @brief 上一次的按键状态（用于"按下沿"判定；业务自己做边沿） */
static int32_t  s_key2_last = -1;
/**
 * @brief 三个 LED 上一次写出去的值（-1 = 未知，保证首次必写）
 *
 * @note  业务侧也做"值没变就不写"：写端口会置脏 → 下一轮 `TaskEnd` 提交 →
 *        即使硬件层短路了寄存器写，**意图槽与提交路径仍要跑一遍**。
 *        这是端口层的正常成本，但每轮无条件写是浪费（板级实测 `write_req` 18 万次）。
 */
static int32_t  s_led_last[3] = { -1, -1, -1 };

/**
 * @brief 写一个 LED（值没变就跳过）
 * @param[in] idx 0=红 1=绿 2=蓝
 * @param[in] on  1=亮 0=灭（逻辑值；物理电平由 cfg_io 的 active_high 换算）
 */
static void led_write(uint8_t idx, int32_t on)
{
    if (s_led_last[idx] == on) {
        return;
    }
    s_led_last[idx] = on;
    if (idx == 0U) {
        (void)Rte_Write_LocalLedR(on, (Rte_TicketType *)0);
    } else if (idx == 1U) {
        (void)Rte_Write_LocalLedG(on, (Rte_TicketType *)0);
    } else {
        (void)Rte_Write_LocalLedB(on, (Rte_TicketType *)0);
    }
}

/**
 * @brief 周期 runnable（由生成的 `rte_task_body` 调用，已在任务激活窗口内）
 *
 * @note  本函数里**没有**任何 `Sig_*` / `IoHwAb_*` / `hal_*` 调用 —— 这是分层的直接证据。
 * @note  读端口失败（网络 `E_ACQUIRE`）时直接返回：本轮不产生意图。
 *        本地端口的失败**不会**让本函数提前返回（合同 L8）—— 它通过 `quality=ERROR`
 *        表达，业务照常执行，这正是"故障时还能进保护"的前提。
 */
void body_run(void)
{
    int32_t mode = 0;
    int32_t key1 = 0;
    int32_t key2 = 0;
    int32_t poti = 0;
    Rte_MetaType meta;
    Rte_MetaType kmeta;

    /* ── 1) 本地入 → 本地出：按键 1 直接跟随红灯（含极性：端口已按低有效换算） ── */
    if (Rte_Read_LocalKey1(&key1, &kmeta) == RTE_OK) {
        /* 质量不是 VALID 时不要拿它做决定：INIT 是"还没采到"，ERROR 是"采坏了"。
         * STALE 允许使用（值来自最后一次成功采样），这也正是"按键 100 ms 没动"
         * 时的正常状态。 */
        if ((kmeta.quality == RTE_Q_VALID) || (kmeta.quality == RTE_Q_STALE)) {
            led_write(0U, key1);
        }
    }

    /* ── 2) 本地入 → CAN 出：按键 2 的**按下沿**映射成枚举 ──
     *    业务自己做边沿（端口只有"值 + 质量 + seq"，没有事件，T29a 已知限制 §10.1）。
     *    注意：这里用 kmeta.seq 判"有没有新样本"，不是用 cycle。 */
    if (Rte_Read_LocalKey2(&key2, &kmeta) == RTE_OK) {
        if ((kmeta.quality == RTE_Q_VALID) || (kmeta.quality == RTE_Q_STALE)) {
            if (key2 != s_key2_last) {
                s_key2_last = key2;
                (void)Rte_Write_CmdMode((key2 != 0) ? 1 : 2, (Rte_TicketType *)0);
            }
        }
    }

    /* ── 3) CAN 入 → 本地出：网络枚举驱动绿灯 ── */
    if (Rte_Read_BenchMode(&mode, &meta) == RTE_OK) {
        if (s_ready == 0U) {
            s_ready = 1U;
            s_last_seq = meta.seq;      /* 首轮只建基线：不把矩阵初值当命令发出去 */
        } else if (meta.seq != s_last_seq) {
            s_last_seq = meta.seq;
            (void)Rte_Write_CmdMode((mode == 1) ? 1 : 2, (Rte_TicketType *)0);
        }
        /* 绿灯跟随 bench_mode：On(1) → 亮。质量不合格时按"灭"处理，
         * 避免拿一个不知道新不新的值点灯。 */
        led_write(1U, ((mode == 1) && (meta.quality == RTE_Q_VALID)) ? 1 : 0);
    }

    /* ── 4) 模拟入 → 本地出：电位计 > 2.5 V 点亮蓝灯 ──
     *    端口值单位是 V×1000（cfg_io 的 cal_unit=V），所以阈值写 2500。 */
    if (Rte_Read_LocalPoti(&poti, &kmeta) == RTE_OK) {
        if ((kmeta.quality == RTE_Q_VALID) || (kmeta.quality == RTE_Q_STALE)) {
            led_write(2U, (poti > 2500) ? 1 : 0);
        }
    }
}
