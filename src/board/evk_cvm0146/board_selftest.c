/**
 * @file    board_selftest.c
 * @brief   框架自检实现：心跳 / 按键去抖 / ADC 周期采样
 *
 * @details 三个动作都用**绝对时刻**推进，与调用频率无关：
 * @code
 *   if (now 未到点)                → 这一轮什么都不做
 *   next = next + period          → 到点动作，基准前移（不累加漂移）
 *   if (now 落后超过一个周期)      → 只做一次，基准重设为 now + period（不补做）
 * @endcode
 * 这样即使某一轮被别处拖长（比如 shell 打印），也不会连续补做、制造突发。
 *
 * @section SELFTEST_ADC ADC 的争用边界
 * 本平台 ADC 走**软件触发单槽**（见 `hal_adc.h`），`hal_adc_read_raw()` 会阻塞到转换
 * 完成。12-bit 单次转换在微秒级，但仍要把它计入 `adc_us_max` —— 这是"慢外设会不会
 * 拖垮整轮"的直接证据。周期取 50 ms，远大于转换时间，不会成为负载。
 *
 * @note 全部故障只计数不阻塞：ADC 返回错误就 `adc_err++` 并跳过本次，
 *       下一周期自然重试 —— 自检自身不能成为不稳定源。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初版：LED_R 500 ms 心跳、BTN1 20 ms 去抖、POT1 50 ms 采样；周期用绝对时刻，故障只计数 |
 * | V1.1.0 | 2026-10-28 | binbina | codex 评审：① 新增轮间隔统计（`period_us_max/min`、`stall`）；② 新增 `long_gap`——DWT 差值在 >35.79 s 会折叠，用毫秒粗判识别并把该拍判为无效测量；③ 首次 `task` 才建立周期相位（原实现 `init` 就定相位，若首次调用被 `board_attach` 推迟 ~23 ms，首个心跳间隔会显示 477 ms 而非 500 ms） |
 * | V1.2.0 | 2026-10-29 | binbina | **T29a 所有权移交**：删除 LED 物理写（原 122/221 行）与 ADC 自测双读 —— 物理指示改由 RTE 端口经 IoHwAb 承载，自检只保留心跳计数与轮间隔统计；`CONFIG_IOHWAB` 打开时 ADC 自测整段裁掉（避免与 `LocalPoti` 双读同一通道） |
 *
 * @ingroup board
 */

#include <stddef.h>
#include <string.h>     /* memset —— 统计复位，不依赖上层头间接带入 */

#include "board_selftest.h"

#include "hal.h"
#include "hal_adc.h"
#include "hal_dio.h"
#include "hal_systick.h"
#include "periph/cfg_port.h"

/** @brief 心跳周期（ms）—— LED 每 500 ms 翻转一次，肉眼可见"活着" */
#define SELFTEST_BEAT_MS        (500U)
/** @brief 心跳迟到门限（ms）—— 超过它说明主循环被卡了 >20 ms */
#define SELFTEST_BEAT_LATE_MS   (SELFTEST_BEAT_MS + 20U)
/** @brief 按键去抖窗口（ms）—— 电平稳定这么久才认一次变化 */
#define SELFTEST_KEY_DEBOUNCE_MS (20U)
/** @brief ADC 采样周期（ms） */
#define SELFTEST_ADC_MS         (50U)
/** @brief 轮间隔超过它就计一次 stall（us）—— 空闲实测整轮 57~68 us，留 10 倍余量 */
#define SELFTEST_STALL_US       (600U)
/** @brief 超过这个毫秒数认为"间隔已超出 DWT 量程"，该拍测量无效（120 MHz 下 35.79 s） */
#define SELFTEST_GAP_LIMIT_MS   (30000U)

/** @brief ADC0 电位计 1 的物理通道号（PTC14 = ADC0_SE12，见 cfg_adc.c 的 channel_phys） */
#define SELFTEST_ADC_INSTANCE   (0U)
#define SELFTEST_ADC_PHYS_CH    (0x0CU)

/** @brief 判"已到点"：无符号差值小于半个量程（32 位回绕安全，口径同 com.c） */
#define SELFTEST_REACHED(now, deadline)  (((uint32_t)((now) - (deadline))) < 0x80000000UL)

/** @brief 饱和自增：回绕会让"跑了很久"看成"刚起步" */
static void sat_inc(uint32_t *p)
{
    if (*p < 0xFFFFFFFFU) {
        (*p)++;
    }
}

static board_selftest_stat_t s_stats;
static uint32_t s_next_beat_ms;
static uint32_t s_last_beat_ms;
static uint32_t s_next_adc_ms;

/** @brief 按键去抖状态 */
static uint8_t  s_key_raw;       /**< 上次采样到的原始电平（0=按下） */
static uint8_t  s_key_stable;    /**< 已确认的稳定电平 */
static uint32_t s_key_since_ms;  /**< 当前原始电平从何时开始（ms） */

/** @brief 上次进入本函数的 DWT 时刻（算轮间隔用） */
static uint32_t s_last_poll_cyc;
/** @brief 上次的毫秒时刻（识别"间隔超出 DWT 量程"的粗判） */
static uint32_t s_last_poll_ms;
/** @brief 1 = 已形成一次有效间隔（首轮没有"上一次"，要跳过） */
static uint32_t s_period_ready;
/** @brief 0 = 周期相位尚未建立；由首次 task 建立（而不是 init） */
static uint8_t  s_phase_armed;

static uint8_t s_inited;

/**
 * @brief 统计清零：保留 `loops` / `keys` / `clears` 三个"元计数"
 *
 * @details 按键清的是**观测数据**（心跳间隔、ADC 范围、错误数），
 *          但"主循环跑了多少轮""按了多少次""清了多少次"属于事件记录本身，
 *          被清掉就再也说不清"到底测过几轮"了。
 * @note   自测用例 T6/T7 抓到的原缺陷：`keys` 在自增后立刻被本函数清零，
 *          导致"按下一次，计数却永远是 0"。
 */
static void stats_clear(void)
{
    uint32_t keep_loops  = s_stats.loops;
    uint32_t keep_keys   = s_stats.keys;
    uint32_t keep_clears = s_stats.clears;

    (void)memset(&s_stats, 0, sizeof(s_stats));
    s_stats.loops  = keep_loops;
    s_stats.keys   = keep_keys;
    s_stats.clears = keep_clears;
    s_stats.adc_raw_min = 0xFFFFU;   /* 重新开始观测 */
    s_stats.adc_raw_max = 0U;
    sat_inc(&s_stats.clears);
}

/** @brief 一次心跳动作：翻转 LED、算间隔、判迟到 */
static void beat_once(uint32_t now)
{
    uint32_t gap;

    /* ★ 所有权已移交（T29a 评审 P0-2）：本自检**不再写** port_LED_R。
     *   若这里继续翻转，RTE 要求灭灯时心跳仍会把它点亮，
     *   出现"灯随机亮、而 rte stat 显示一切正常"的假象。
     *   物理指示改由 RTE 端口 LocalLedR 承载（业务决定怎么点）。
     *   心跳本身仍有价值：beats / gap_max / gap_min 反映调度健康度。 */
    sat_inc(&s_stats.beats);

    if (s_stats.beats >= 2U) {
        gap = now - s_last_beat_ms;
        if (gap > s_stats.beat_gap_max) {
            s_stats.beat_gap_max = gap;
        }
        if ((s_stats.beat_gap_min == 0U) || (gap < s_stats.beat_gap_min)) {
            s_stats.beat_gap_min = gap;
        }
        if (gap > SELFTEST_BEAT_LATE_MS) {
            sat_inc(&s_stats.beat_late);    /* 主循环被卡了；只记，不打断 */
        }
    }
    s_last_beat_ms = now;
}

/** @brief 一次按键动作：按下（低电平）时清统计，便于反复测 */
static void key_confirmed(uint8_t level)
{
    if (level == 0U) {
        sat_inc(&s_stats.keys);
        stats_clear();
    }
}

/** @brief 按键去抖：电平稳定 SELFTEST_KEY_DEBOUNCE_MS 才认一次变化 */
static void key_poll(uint32_t now)
{
    bool level = true;

    if (hal_dio_read(&port_BTN1, &level) != HAL_OK) {
        return;                     /* 读失败就跳过，不影响心跳与采样 */
    }

    {
        uint8_t raw = (level ? 1U : 0U);

        if (raw != s_key_raw) {
            s_key_raw = raw;
            s_key_since_ms = now;
            return;                 /* 刚变化：等它稳下来 */
        }
        if ((raw != s_key_stable) &&
            ((now - s_key_since_ms) >= SELFTEST_KEY_DEBOUNCE_MS)) {
            s_key_stable = raw;
            key_confirmed(raw);
        }
    }
}

#if !defined(CONFIG_IOHWAB)
/* 启用 IoHwAb 时 ADC 采样权已移交（见调用点的说明），本函数一并裁掉，
 * 免得留下"永远不调用"的死代码（IAR 会报 Pe177）。 */
/**
 * @brief 一次 ADC 采样：记录耗时、原始值及其范围
 *
 * @details 耗时用 DWT 周期差换算（`hal_systick_cycles_to_us`），**先取起点再调用**，
 *          把 HAL 内部的等待一起算进去 —— 这正是"慢外设会不会拖垮整轮"要看的量。
 * @note 失败时**不更新** `adc_raw`：保留上一次有效值，避免把坏值当成新数据。
 */
static void adc_once(void)
{
    uint16_t raw = 0U;
    uint32_t start = hal_systick_cycles();
    hal_status_t rc = hal_adc_read_raw(SELFTEST_ADC_INSTANCE, SELFTEST_ADC_PHYS_CH, &raw);
    uint32_t used_us = hal_systick_cycles_to_us(hal_systick_cycles() - start);

    if (used_us > s_stats.adc_us_max) {
        s_stats.adc_us_max = used_us;
    }
    if (rc != HAL_OK) {
        sat_inc(&s_stats.adc_err);
        return;
    }
    sat_inc(&s_stats.adc_ok);
    s_stats.adc_raw = raw;
    if (raw < s_stats.adc_raw_min) {
        s_stats.adc_raw_min = raw;
    }
    if (raw > s_stats.adc_raw_max) {
        s_stats.adc_raw_max = raw;
    }
}
#endif /* !CONFIG_IOHWAB */


hal_status_t board_selftest_init(void)
{
    if (s_inited != 0U) {
        return HAL_OK;
    }
    (void)memset(&s_stats, 0, sizeof(s_stats));
    s_stats.adc_raw_min = 0xFFFFU;

    s_phase_armed  = 0U;                    /* 相位由首次 task 建立（见 task 里注释） */
    s_period_ready = 0U;                    /* 首轮没有"上一次"，不算间隔 */
    s_last_poll_ms = hal_systick_ms();
    s_key_raw      = 1U;                    /* 上拉：松开为高 */
    s_key_stable   = 1U;
    s_key_since_ms = s_next_beat_ms;

    /* ★ 上电安全电平由 IoHwAb_Init 统一写（cfg_io 的 safe_value），
     *   本自检不再碰任何 LED —— 否则两个所有者会互相覆盖。 */

    s_inited = 1U;
    return HAL_OK;
}

void board_selftest_task(void)
{
    uint32_t now;

    if (s_inited == 0U) {
        return;
    }
    now = hal_systick_ms();
    sat_inc(&s_stats.loops);

    /* ── 周期相位：由**首次 task** 建立，不在 init 里定 ──
     * 原实现 init 就记下相位，而 init 之后还有 board_attach 的启动横幅要输出，
     * 首次 task 会被推迟 ~23 ms ⇒ 第一个心跳间隔显示 477 ms 而不是 500 ms。
     * 那不是抖动，是"相位起点选错了"。 */
    if (s_phase_armed == 0U) {
        s_next_beat_ms = now;
        s_last_beat_ms = now;      /* 首次 task 立刻心跳一次 */
        s_next_adc_ms  = now;
        s_phase_armed  = 1U;
    }

    /* ── 轮间隔：主循环停顿的**直接**证据（微秒级）──
     * 心跳是 500 ms 粒度，落在两次心跳之间的停顿它看不见；这一项每次调用都比。 */
    {
        uint32_t cyc = hal_systick_cycles();
        uint32_t gap_ms = now - s_last_poll_ms;

        if (s_period_ready != 0U) {
            if (gap_ms >= SELFTEST_GAP_LIMIT_MS) {
                /* 间隔已超过 DWT 一个量程（35.79 s），差值会**折叠**成小值：
                 * 此时不能拿它更新 max/min，否则"长阻塞"被记成"很正常"。
                 * 单独计数并声明本拍无效，让"测量失效"本身可见。 */
                sat_inc(&s_stats.long_gap);
            } else {
                uint32_t gap_us = hal_systick_cycles_to_us(cyc - s_last_poll_cyc);

                if (gap_us > s_stats.period_us_max) {
                    s_stats.period_us_max = gap_us;
                }
                if ((s_stats.period_us_min == 0U) || (gap_us < s_stats.period_us_min)) {
                    s_stats.period_us_min = gap_us;
                }
                if (gap_us > SELFTEST_STALL_US) {
                    sat_inc(&s_stats.stall);    /* 只计数：观测者不能反过来打断 */
                }
            }
        }
        s_last_poll_cyc = cyc;
        s_last_poll_ms  = now;
        s_period_ready  = 1U;
    }

    /* ── 心跳 ── */
    if (SELFTEST_REACHED(now, s_next_beat_ms)) {
        if ((now - s_next_beat_ms) >= SELFTEST_BEAT_MS) {
            /* 落后超过一个周期（被别处拖长了）：只翻一次，基准重设，不补翻 */
            s_next_beat_ms = now + SELFTEST_BEAT_MS;
        } else {
            s_next_beat_ms += SELFTEST_BEAT_MS;
        }
        beat_once(now);
    }

    /* ── 按键 ── */
    key_poll(now);

    /* ── ADC ── */
    if (SELFTEST_REACHED(now, s_next_adc_ms)) {
#if !defined(CONFIG_IOHWAB)
        /* ★ 采样权已移交 IoHwAb（T29a）：本平台 ADC 是**软件触发单槽**，
         *   两处并发读会互相打断转换。启用 IoHwAb 时自检不再直读；
         *   看模拟量用 `io stat` / `rte read`（走 IoHwAb 快照）。 */
        adc_once();
#endif
        if ((now - s_next_adc_ms) >= SELFTEST_ADC_MS) {
            s_next_adc_ms = now + SELFTEST_ADC_MS;
        } else {
            s_next_adc_ms += SELFTEST_ADC_MS;
        }
    }
}

void board_selftest_clear(void)
{
    if (s_inited == 0U) {
        return;
    }
    stats_clear();
    s_period_ready = 0U;    /* 清完重新建立基线，避免把"清零前的最后一拍"算成间隔 */
    s_phase_armed  = 0U;    /* 心跳/ADC 相位也重建，否则首拍可能"立刻到期"被误读 */
}

void board_selftest_get_stats(board_selftest_stat_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_stats;
}
