/**
 * @file    cfg_io.c
 * @brief   本地 I/O 三表实现（纯数据，零逻辑）
 *
 * @details EVK-CVM0146 台架配置：
 *          - 按键 BTN1/2/3 = PTA12/13/14，内部上拉、**按下为低**（低有效）
 *          - RGB 灯 LED_R/G/B = PTD1/PTD3/PTA17，推挽、**0=亮**（低有效）
 *          - 电位计 = ADC0_SE12 / PTC14
 *
 *          引脚来源：`cfg_port.c` 已注册的板级常驻 IO（不属于任何外设，恒注册）。
 *          本表**只引用**这些句柄，不重新配置引脚方向或电气属性（Port 是唯一所有者）。
 *
 * @section CFG_IO_DIAG_EVK 为什么 EVK 的诊断能力是 0
 *          板上 LED 是纯推挽 GPIO，**没有任何电流/电压反馈**，物理上无法检测对地短路或开路。
 *          所以：
 *            - `cfg_io_resource_t::capability` 不含 `CFG_IO_CAP_DIAG_*`；
 *            - `cfg_io_signal_t::diag_faults` 必须为 0，且 `recovery_policy = NONE`。
 *          若在这里"先填上"诊断要求，`IoHwAb_Init` 的"要求 ⊆ 能力"校验会直接拒绝启动 ——
 *          这是**故意的**：宁可不启动，也不要假装有诊断。
 *          正式板（有反馈）到位后只改本表。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @ingroup cfg_periph
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：7 个逻辑信号（按键×3 / 电位计 / RGB×3），EVK 无诊断能力如实登记 |
 * | V1.1.0 | 2026-10-30 | binbina | T36：route 拆 `device/channel`（7 条 DIRECT 同步改）、新增 RS2260 组/片表与访问器（EVK 零组，不定义空数组） |
 * | V1.2.0 | 2026-10-30 | binbina | T37：新增扩展器表访问器（EVK 零实例，不定义空数组） |
 */

#include <stddef.h>          /* size_t（_Static_assert 用）*/

#include "periph/cfg_io.h"

#include "periph/cfg_port.h"   /* port_BTN1/2/3、port_LED_R/G/B 的 extern 声明 */

/* ══════════════════════════════════════════════════════════════
 * 表 1：物理资源（板级）
 * ══════════════════════════════════════════════════════════════ */

/** @brief 物理资源表（引脚 + ADC 通道） */
static const cfg_io_resource_t s_res[] = {
    /*  名称            类型            能力                      实例 通道  引脚 */
    { .name = "PTA12",       .type = CFG_IO_RES_PIN, .capability = CFG_IO_CAP_DI,
      .instance = 0U, .phys_ch = 0U, .pin = &port_BTN1 },
    { .name = "PTA13",       .type = CFG_IO_RES_PIN, .capability = CFG_IO_CAP_DI,
      .instance = 0U, .phys_ch = 0U, .pin = &port_BTN2 },
    { .name = "PTA14",       .type = CFG_IO_RES_PIN, .capability = CFG_IO_CAP_DI,
      .instance = 0U, .phys_ch = 0U, .pin = &port_BTN3 },
    { .name = "PTD1",        .type = CFG_IO_RES_PIN, .capability = CFG_IO_CAP_DO,
      .instance = 0U, .phys_ch = 0U, .pin = &port_LED_R },
    { .name = "PTD3",        .type = CFG_IO_RES_PIN, .capability = CFG_IO_CAP_DO,
      .instance = 0U, .phys_ch = 0U, .pin = &port_LED_G },
    { .name = "PTA17",       .type = CFG_IO_RES_PIN, .capability = CFG_IO_CAP_DO,
      .instance = 0U, .phys_ch = 0U, .pin = &port_LED_B },
    /* ADC0_SE12 = PTC14：见 cfg_adc.c 的 CFG_ADC0_SE12（channel_phys = 0x0C） */
    { .name = "ADC0_SE12",   .type = CFG_IO_RES_ADC, .capability = CFG_IO_CAP_AI,
      .instance = 0U, .phys_ch = 0x0CU, .pin = NULL },
};

/* ══════════════════════════════════════════════════════════════
 * 表 2：物理路径（资源引用 + 路径类型）
 * ══════════════════════════════════════════════════════════════ */

/** @brief 物理路径表（T29a 只有 DIRECT_*） */
static const cfg_io_route_t s_route[] = {
    { .resource = 0U, .device = CFG_IO_DEVICE_NONE, .path = CFG_IO_PATH_DIRECT_DIN,  .channel = 0U },  /* PTA12 → BTN1 */
    { .resource = 1U, .device = CFG_IO_DEVICE_NONE, .path = CFG_IO_PATH_DIRECT_DIN,  .channel = 0U },  /* PTA13 → BTN2 */
    { .resource = 2U, .device = CFG_IO_DEVICE_NONE, .path = CFG_IO_PATH_DIRECT_DIN,  .channel = 0U },  /* PTA14 → BTN3 */
    { .resource = 3U, .device = CFG_IO_DEVICE_NONE, .path = CFG_IO_PATH_DIRECT_DOUT, .channel = 0U },  /* PTD1  → LED_R */
    { .resource = 4U, .device = CFG_IO_DEVICE_NONE, .path = CFG_IO_PATH_DIRECT_DOUT, .channel = 0U },  /* PTD3  → LED_G */
    { .resource = 5U, .device = CFG_IO_DEVICE_NONE, .path = CFG_IO_PATH_DIRECT_DOUT, .channel = 0U },  /* PTA17 → LED_B */
    { .resource = 6U, .device = CFG_IO_DEVICE_NONE, .path = CFG_IO_PATH_DIRECT_AIN,  .channel = 0U },  /* ADC0_SE12 → 电位计 */
};

/* ══════════════════════════════════════════════════════════════
 * 表 3：逻辑信号（产品绑定）
 * ══════════════════════════════════════════════════════════════ */

/**
 * @brief 逻辑信号表
 *
 * @note 按键：`active_high = 0`（按下接地为低），去抖 20 ms（沿用 `board_selftest` 台架实测值；
 *       功能规范未规定该参数，不得声称"符合规范"）。
 * @note 电位计：`raw × 5000 / 4095` 得 **mV**，即 **V × 1000**，故 `cal_unit = V`。
 *       若误填 mV，`PHYS_MILLI` 满量程会变成 5 000 000（千倍差）。
 * @note RGB：`active_high = 0`（0=亮），`safe_value = 0`（逻辑"灭"）。
 *       物理高 = 灭，由 `active_high` 换算，配置里不出现物理电平。
 */
static const cfg_io_signal_t s_sig[] = {
    /* ── 数字输入：按键 ── */
    { .id = CFG_IO_SIG_LOCALKEY1, .route = 0U, .name = "LocalKey1",
      .dir = CFG_IO_DIR_DI, .kind = CFG_IO_KIND_BOOL,
      .active_high = 0U, .enabled = 1U,
      .period_ms = 10U, .max_age_ms = 100U, .debounce_ms = 20U,
      .recovery_policy = CFG_IO_RECOV_NONE,
      .diag_faults = 0U, .diag_action_short = CFG_IO_DIAG_KEEP,
      .diag_action_open = CFG_IO_DIAG_KEEP, .reserved = 0U,
      .detect_period_ms = 0U, .shutdown_budget_ms = 0U,
      .cal_scale_num = 0, .cal_scale_den = 1U, .cal_unit = CFG_IO_UNIT_NONE,
      .initial_value = 0, .safe_value = 0 },

    { .id = CFG_IO_SIG_LOCALKEY2, .route = 1U, .name = "LocalKey2",
      .dir = CFG_IO_DIR_DI, .kind = CFG_IO_KIND_BOOL,
      .active_high = 0U, .enabled = 1U,
      .period_ms = 10U, .max_age_ms = 100U, .debounce_ms = 20U,
      .recovery_policy = CFG_IO_RECOV_NONE,
      .diag_faults = 0U, .diag_action_short = CFG_IO_DIAG_KEEP,
      .diag_action_open = CFG_IO_DIAG_KEEP, .reserved = 0U,
      .detect_period_ms = 0U, .shutdown_budget_ms = 0U,
      .cal_scale_num = 0, .cal_scale_den = 1U, .cal_unit = CFG_IO_UNIT_NONE,
      .initial_value = 0, .safe_value = 0 },

    { .id = CFG_IO_SIG_LOCALKEY3, .route = 2U, .name = "LocalKey3",
      .dir = CFG_IO_DIR_DI, .kind = CFG_IO_KIND_BOOL,
      .active_high = 0U, .enabled = 1U,
      .period_ms = 10U, .max_age_ms = 100U, .debounce_ms = 20U,
      .recovery_policy = CFG_IO_RECOV_NONE,
      .diag_faults = 0U, .diag_action_short = CFG_IO_DIAG_KEEP,
      .diag_action_open = CFG_IO_DIAG_KEEP, .reserved = 0U,
      .detect_period_ms = 0U, .shutdown_budget_ms = 0U,
      .cal_scale_num = 0, .cal_scale_den = 1U, .cal_unit = CFG_IO_UNIT_NONE,
      .initial_value = 0, .safe_value = 0 },

    /* ── 模拟输入：电位计 ── */
    { .id = CFG_IO_SIG_LOCALPOTI, .route = 6U, .name = "LocalPoti",
      .dir = CFG_IO_DIR_AI, .kind = CFG_IO_KIND_PHYS_MILLI,
      .active_high = 0U,     /* 模拟量不参与极性判断 */
      .enabled = 1U,
      .period_ms = 50U, .max_age_ms = 200U, .debounce_ms = 0U,
      .recovery_policy = CFG_IO_RECOV_NONE,
      .diag_faults = 0U, .diag_action_short = CFG_IO_DIAG_KEEP,
      .diag_action_open = CFG_IO_DIAG_KEEP, .reserved = 0U,
      .detect_period_ms = 0U, .shutdown_budget_ms = 0U,
      .cal_scale_num = 5000, .cal_scale_den = 4095U, .cal_unit = CFG_IO_UNIT_V,
      .initial_value = 0, .safe_value = 0 },

    /* ── 数字输出：RGB ── */
    { .id = CFG_IO_SIG_LOCALLEDR, .route = 3U, .name = "LocalLedR",
      .dir = CFG_IO_DIR_DO, .kind = CFG_IO_KIND_BOOL,
      .active_high = 0U,     /* 0 = 亮 */
      .enabled = 1U,
      .period_ms = 0U,       /* 输出无采样周期；执行随提交 */
      .max_age_ms = 0U, .debounce_ms = 0U,
      .recovery_policy = CFG_IO_RECOV_NONE,   /* EVK 无诊断硬件 */
      .diag_faults = 0U,
      .diag_action_short = CFG_IO_DIAG_FORCE_SAFE, .diag_action_open = CFG_IO_DIAG_KEEP,
      .reserved = 0U,
      .detect_period_ms = 0U, .shutdown_budget_ms = 0U,
      .cal_scale_num = 0, .cal_scale_den = 1U, .cal_unit = CFG_IO_UNIT_NONE,
      .initial_value = 0, .safe_value = 0 },  /* 逻辑灭 */

    { .id = CFG_IO_SIG_LOCALLEDG, .route = 4U, .name = "LocalLedG",
      .dir = CFG_IO_DIR_DO, .kind = CFG_IO_KIND_BOOL,
      .active_high = 0U, .enabled = 1U,
      .period_ms = 0U, .max_age_ms = 0U, .debounce_ms = 0U,
      .recovery_policy = CFG_IO_RECOV_NONE,
      .diag_faults = 0U,
      .diag_action_short = CFG_IO_DIAG_FORCE_SAFE, .diag_action_open = CFG_IO_DIAG_KEEP,
      .reserved = 0U,
      .detect_period_ms = 0U, .shutdown_budget_ms = 0U,
      .cal_scale_num = 0, .cal_scale_den = 1U, .cal_unit = CFG_IO_UNIT_NONE,
      .initial_value = 0, .safe_value = 0 },

    { .id = CFG_IO_SIG_LOCALLEDB, .route = 5U, .name = "LocalLedB",
      .dir = CFG_IO_DIR_DO, .kind = CFG_IO_KIND_BOOL,
      .active_high = 0U, .enabled = 1U,
      .period_ms = 0U, .max_age_ms = 0U, .debounce_ms = 0U,
      .recovery_policy = CFG_IO_RECOV_NONE,
      .diag_faults = 0U,
      .diag_action_short = CFG_IO_DIAG_FORCE_SAFE, .diag_action_open = CFG_IO_DIAG_KEEP,
      .reserved = 0U,
      .detect_period_ms = 0U, .shutdown_budget_ms = 0U,
      .cal_scale_num = 0, .cal_scale_den = 1U, .cal_unit = CFG_IO_UNIT_NONE,
      .initial_value = 0, .safe_value = 0 },
};

/* ══════════════════════════════════════════════════════════════
 * 表长自检（`[]` 定义 + sizeof 断言是**有效**的；显式大小 + sizeof 才是恒真）
 * ══════════════════════════════════════════════════════════════ */

_Static_assert((sizeof(s_res) / sizeof(s_res[0])) == (size_t)CFG_IO_RESOURCE_NUM,
               "cfg_io resource rows != CFG_IO_RESOURCE_NUM (sync the macro)");
_Static_assert((sizeof(s_route) / sizeof(s_route[0])) == (size_t)CFG_IO_ROUTE_NUM,
               "cfg_io route rows != CFG_IO_ROUTE_NUM (sync the macro)");
_Static_assert((sizeof(s_sig) / sizeof(s_sig[0])) == (size_t)CFG_IO_SIGNAL_NUM,
               "cfg_io signal rows != CFG_IO_SIGNAL_NUM (sync the macro)");

/* ══════════════════════════════════════════════════════════════
 * RS2260 组 / 片（T36）：EVK 无硬件 ⇒ 两表为空
 *
 * NUM>0 时的**必需写法**（保持"宏 == 行数"这条断言继续有效）：
 *
 *   #if (CFG_IO_MUX_GROUP_NUM > 0U)
 *   static const cfg_io_mux_group_t s_mux_group[] = { ... };
 *   _Static_assert((sizeof(s_mux_group) / sizeof(s_mux_group[0])) == (size_t)CFG_IO_MUX_GROUP_NUM,
 *                  "CFG_IO_MUX_GROUP_NUM must match table rows");
 *   #endif
 *
 * 零组时**不定义任何数组**：C 不允许零长数组，塞一行占位会变成"假数据"，
 * 也会让 sizeof 断言变成恒真（T36 §8.3 / 评审 B1）。
 * ══════════════════════════════════════════════════════════════ */

/* ══════════════════════════════════════════════════════════════
 * 只读访问器（cfg 层允许的唯一函数形态）
 * ══════════════════════════════════════════════════════════════ */

const cfg_io_resource_t *cfg_io_resources(uint16_t *num)
{
    if (num != NULL) {
        *num = CFG_IO_RESOURCE_NUM;
    }
    return s_res;
}

const cfg_io_route_t *cfg_io_routes(uint16_t *num)
{
    if (num != NULL) {
        *num = CFG_IO_ROUTE_NUM;
    }
    return s_route;
}

const cfg_io_signal_t *cfg_io_signals(uint16_t *num)
{
    if (num != NULL) {
        *num = CFG_IO_SIGNAL_NUM;
    }
    return s_sig;
}

const cfg_io_mux_group_t *cfg_io_mux_groups(uint16_t *num)
{
    if (num != NULL) {
        *num = CFG_IO_MUX_GROUP_NUM;
    }
#if (CFG_IO_MUX_GROUP_NUM > 0U)
    return s_mux_group;
#else
    return NULL;    /* 零组：调用方必须先判数量再解引用 */
#endif
}

const cfg_io_mux_chip_t *cfg_io_mux_chips(uint16_t *num)
{
    if (num != NULL) {
        *num = CFG_IO_MUX_CHIP_NUM;
    }
#if (CFG_IO_MUX_CHIP_NUM > 0U)
    return s_mux_chip;
#else
    return NULL;
#endif
}

const cfg_io_expander_t *cfg_io_expanders(uint16_t *num)
{
    if (num != NULL) {
        *num = CFG_IO_EXP_NUM;
    }
#if (CFG_IO_EXP_NUM > 0U)
    return s_exp;
#else
    return NULL;    /* 零实例：调用方必须先判数量 */
#endif
}
