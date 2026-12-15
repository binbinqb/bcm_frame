/**
 * @file    cfg_can.c
 * @brief   CAN 通道配置表实现（CVM014x）
 *
 * @warning ★★ **本文件由工具生成，不要手改** ★★
 *          真源：`tools/cfg_tool/config/bcm_l1/cfg.yaml` @ rev ebee6146c459
 *          重新生成：`python tools/cfg_tool/backend/cfg_tool/cli.py gen`
 *          校验新鲜度：`python tools/cfg_tool/backend/cfg_tool/cli.py gen --check`
 *
 *          要改 CAN 配置请改 YAML：帧加一条 `frames:` 项，通道参数改 `channels:`。
 *          手改本文件会在下次生成时被覆盖，且 `gen --check` 会报红。
 *
 * @details 三个固定槽位（CAN0/1/2）的启用状态由 Kconfig 的 `CONFIG_CAN_x` 决定；
 *          未启用的槽位保留为 `bus = NULL / enabled = 0`，使上层遍历口径恒定
 *          （见 `cfg_can.h` §CFG_CAN_LAYOUT）。
 *
 *          | 槽位 | 引脚（RX/TX，STB）      | 用途 | 验证状态 |
 *          |------|------------------------|------|----------|
 *          | CAN0 | PTE4 / PTE5，PTC1（低） | 车身网络（台架通道 0） | **CAN0/1 正常路径台架通过** |
 *          | CAN1 | PTC6 / PTC7，PTE13（低）| 第二路（台架通道 1）   | **同上** |
 *          | CAN2 | PTE25 / PTE24，PTE23（低）| 预留 | **未接 Kvaser，仅编译验证** |
 *
 *          引脚复用由 `cfg_port.c` 按同名 `CONFIG_CAN_x` 注册（本表只管参数）。
 *
 * @note    波特率见各通道 BAUD，收发邮箱之和不得超过中断覆盖范围。
 *
 * @note    `enabled` 与 Kconfig 必须一致：开了 `CONFIG_CAN_1` 却给它 `enabled = 0`
 *          等于"编译进来但不启动"，属配置矛盾；生成器按 `enabled_when` 产出
 *          `#if/#else` 成对分支，结构上不给出这种组合。
 *
 * @author  binbina
 * @version V1.4.0
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | 1.0.0 | 2026-10-27 | binbina | 初版：CAN 进 Kconfig 的生产集成 |
 * | V1.1.0 | 2026-10-29 | binbina | 补**联合约束**：数量/波特率提为整数宏（结构体与断言共用同一组值） |
 * | V1.2.0 | 2026-11-01 | binbina | CAN0 增加标准与扩展诊断 RX 滤波，4 RX |
 * | V1.2.1 | 2026-11-03 | binbina | 双网 EVK 测试配置与装配 |
 * | V1.3.0 | 2026-11-06 | binbina | 改为 cfg_tool 生成：RX 数量由帧数派生，删去手写计数 |
 * | V1.4.0 | 2026-12-15 | binbina | 生成收发邮箱总数断言，移除过期速率说明 |
 *
 * @ingroup cfg_periph
 */

#include <stddef.h>

#include "periph/cfg_can.h"
#include "hal_can.h"        /* hal_can0/1/2 实例声明 */
#include "autoconf.h"


/* ── CAN0：CAN0_BODY ────────────────────────────── */
#if defined(CONFIG_CAN_0)
/** @brief CAN0_BODY 的 RX 滤波表（由 YAML 的 frames 段派生） */
static const hal_can_mb_filter_t s_filter_can0[] = {
    { .id = 0x621U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD },
    { .id = 0x123U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT },
    /* 诊断：**29 位**，值取自 Q/FT R487 + IDM DiagData V1.1 `1.General`
     *   物理请求 0x18DA56F9（18DA + ECU 0x56 + 诊断仪 0xF9）
     *   功能请求 0x18DBFFF9（18DB + 功能地址 0xFF + 诊断仪 0xF9）
     *   响应   0x18DAF956（18DA + 诊断仪 0xF9 + ECU 0x56）
     * 三条全是扩展帧：**不要**按 ID 数值判断长短帧，IDE 由本表决定。
     */
    { .id = 0x18DA56F9U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT },
    { .id = 0x18DBFFF9U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT },
#ifdef BCM_F2_TEST_ROUTES
    { .id = 0x510U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD },
#endif
};
/* ★ 数量/波特率先落成整数宏：下面的结构体与文件末尾的 `_Static_assert` **共用同一组值**，
 *   不可能出现"表里填 4、断言里写 2"这种自欺欺人的一致性。
 *   RX 数量已由生成器按帧数派生，不再手写。 */
#define CFG_CAN0_EN      (1U)
#ifdef BCM_F2_TEST_ROUTES
#define CFG_CAN0_RX_NUM  (5U)
#else
#define CFG_CAN0_RX_NUM  (4U)
#endif
#define CFG_CAN0_TX_NUM  (2U)
#define CFG_CAN0_BAUD    (250000U)
/* CAN0 的 MB/波特率表（4 RX + 2 TX，250 kbit/s，诊断总线）
 */
static const hal_can_mb_cfg_t s_mb_can0 = {
    .rx_filter     = s_filter_can0,
    .rx_filter_num = CFG_CAN0_RX_NUM,
    .fifo_enable   = false,
    .tx_mb_num     = CFG_CAN0_TX_NUM,
    .baudrate      = CFG_CAN0_BAUD,
};
#define CFG_CAN0_BUS  (&hal_can0)
#define CFG_CAN0_MB   (&s_mb_can0)
#else
#define CFG_CAN0_EN      (0U)
#define CFG_CAN0_RX_NUM  (0U)
#define CFG_CAN0_TX_NUM  (0U)
#define CFG_CAN0_BAUD    (0U)
#define CFG_CAN0_BUS  ((hal_can_t *)NULL)
#define CFG_CAN0_MB   ((const hal_can_mb_cfg_t *)NULL)
#endif

/* ── CAN1：CAN1_BODY ────────────────────────────── */
#if defined(CONFIG_CAN_1)
/** @brief CAN1_BODY 的 RX 滤波表（由 YAML 的 frames 段派生） */
static const hal_can_mb_filter_t s_filter_can1[] = {
    { .id = 0x621U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD },
    { .id = 0x123U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT },
#ifdef BCM_F2_TEST_ROUTES
    { .id = 0x520U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD },
#endif
};
/* ★ 数量/波特率先落成整数宏：下面的结构体与文件末尾的 `_Static_assert` **共用同一组值**，
 *   不可能出现"表里填 4、断言里写 2"这种自欺欺人的一致性。
 *   RX 数量已由生成器按帧数派生，不再手写。 */
#define CFG_CAN1_EN      (1U)
#ifdef BCM_F2_TEST_ROUTES
#define CFG_CAN1_RX_NUM  (3U)
#else
#define CFG_CAN1_RX_NUM  (2U)
#endif
#define CFG_CAN1_TX_NUM  (2U)
#define CFG_CAN1_BAUD    (500000U)
/* CAN1 的 MB/波特率表（2 RX + 2 TX，500 kbit/s）
 */
static const hal_can_mb_cfg_t s_mb_can1 = {
    .rx_filter     = s_filter_can1,
    .rx_filter_num = CFG_CAN1_RX_NUM,
    .fifo_enable   = false,
    .tx_mb_num     = CFG_CAN1_TX_NUM,
    .baudrate      = CFG_CAN1_BAUD,
};
#define CFG_CAN1_BUS  (&hal_can1)
#define CFG_CAN1_MB   (&s_mb_can1)
#else
#define CFG_CAN1_EN      (0U)
#define CFG_CAN1_RX_NUM  (0U)
#define CFG_CAN1_TX_NUM  (0U)
#define CFG_CAN1_BAUD    (0U)
#define CFG_CAN1_BUS  ((hal_can_t *)NULL)
#define CFG_CAN1_MB   ((const hal_can_mb_cfg_t *)NULL)
#endif

/* ── CAN2：CAN2_RSV ────────────────────────────── */
#if defined(CONFIG_CAN_2)
/** @brief CAN2_RSV 的 RX 滤波表（由 YAML 的 frames 段派生） */
static const hal_can_mb_filter_t s_filter_can2[] = {
    { .id = 0x621U, .mask = 0x000007FFU, .id_type = HAL_CAN_ID_STD },
    { .id = 0x123U, .mask = 0x1FFFFFFFU, .id_type = HAL_CAN_ID_EXT },
};
/* ★ 数量/波特率先落成整数宏：下面的结构体与文件末尾的 `_Static_assert` **共用同一组值**，
 *   不可能出现"表里填 4、断言里写 2"这种自欺欺人的一致性。
 *   RX 数量已由生成器按帧数派生，不再手写。 */
#define CFG_CAN2_EN      (1U)
#define CFG_CAN2_RX_NUM  (2U)
#define CFG_CAN2_TX_NUM  (2U)
#define CFG_CAN2_BAUD    (500000U)
/* CAN2 的 MB/波特率表（RAM 划分数最小，RX 上限 14 项）
 */
static const hal_can_mb_cfg_t s_mb_can2 = {
    .rx_filter     = s_filter_can2,
    .rx_filter_num = CFG_CAN2_RX_NUM,
    .fifo_enable   = false,
    .tx_mb_num     = CFG_CAN2_TX_NUM,
    .baudrate      = CFG_CAN2_BAUD,
};
#define CFG_CAN2_BUS  (&hal_can2)
#define CFG_CAN2_MB   (&s_mb_can2)
#else
#define CFG_CAN2_EN      (0U)
#define CFG_CAN2_RX_NUM  (0U)
#define CFG_CAN2_TX_NUM  (0U)
#define CFG_CAN2_BAUD    (0U)
#define CFG_CAN2_BUS  ((hal_can_t *)NULL)
#define CFG_CAN2_MB   ((const hal_can_mb_cfg_t *)NULL)
#endif

/* ================================================================
 * 联合约束（编译期）
 *
 * 单看每个字段都合法、合起来却矛盾的组合，靠"填表时小心"是守不住的
 * （配置层已由 tools/cfg_tool 生成，这里仍保留断言做最后一道闸）。
 *
 *   1. **启用 ⇒ 数量在硬件上限内**：`hal_can_init` 对超容量是**拒绝**
 *      （`HAL_ERR_NOT_SUPPORTED`），不裁剪、不截断 —— 那是**上电后**才发现的失败，
 *      而矩阵定版后 49 条扩展帧一定会顶到 CAN1/CAN2 的 14 项上限。
 *   2. **启用 ⇒ 至少 1 个 RX、1 个 TX、波特率非 0**：0 是"未配置"的哨兵值，
 *      启用却填 0 等于"启动了但什么也不收/不发"。
 *   3. **未启用 ⇒ 数量与波特率为 0**：防止"关掉了但表里还留着数字"，
 *      以后有人只看数字就以为在用。
 *
 * @note 指针是否非空（启用 ⇒ bus/mb 非 NULL）**不在**这里断言：C 的
 *       `_Static_assert` 只接受整数常量表达式，指针比较不可移植。那一条由
 *       `cfgcheck` R28 在配置期按文本核对（启用/未启用两个分支的宏形态必须匹配）。
 * ================================================================ */
#define CFG_CAN_ASSERT_SLOT(n, cap)                                              \
    _Static_assert((CFG_CAN##n##_RX_NUM + CFG_CAN##n##_TX_NUM) <= HAL_CAN_MB_IRQ_COVER, \
                   "CAN" #n " mailbox count exceeds IRQ coverage");                      \
    _Static_assert(((CFG_CAN##n##_EN == 0U) ||                                   \
                    (CFG_CAN##n##_RX_NUM <= (cap))),                             \
                   "CAN" #n " RX mailboxes exceed this instance hardware cap (hal_can_init rejects)"); \
    _Static_assert(((CFG_CAN##n##_EN == 0U) ||                                   \
                    (CFG_CAN##n##_TX_NUM <= HAL_CAN_TX_MB_CAP)),                 \
                   "CAN" #n " TX mailboxes exceed the hardware cap");                         \
    _Static_assert(((CFG_CAN##n##_EN == 0U) || (CFG_CAN##n##_RX_NUM > 0U)),      \
                   "CAN" #n " enabled but rx mailbox count is 0");                           \
    _Static_assert(((CFG_CAN##n##_EN == 0U) || (CFG_CAN##n##_TX_NUM > 0U)),      \
                   "CAN" #n " enabled but tx mailbox count is 0");                           \
    _Static_assert(((CFG_CAN##n##_EN == 0U) || (CFG_CAN##n##_BAUD > 0U)),        \
                   "CAN" #n " enabled but baudrate is 0");                               \
    _Static_assert(((CFG_CAN##n##_EN != 0U) || (CFG_CAN##n##_RX_NUM == 0U)),     \
                   "CAN" #n " disabled but rx mailbox count is not 0")

CFG_CAN_ASSERT_SLOT(0, HAL_CAN0_RX_MB_CAP);
CFG_CAN_ASSERT_SLOT(1, HAL_CAN1_RX_MB_CAP);
CFG_CAN_ASSERT_SLOT(2, HAL_CAN2_RX_MB_CAP);


/* 槽位顺序 = 实例号顺序（0/1/2）；未启用槽位保留占位，见 cfg_can.h §CFG_CAN_LAYOUT
 * ⚠ 定义**不带显式大小**：写 `[CFG_CAN_COUNT]` 时下面的 sizeof 断言恒真
 *   （sizeof 取声明里的 3，与填了几行无关），少填一行根本检不出来。 */
const cfg_can_channel_t cfg_can_channels[] = {
    { .name = "CAN0_BODY", .bus = CFG_CAN0_BUS, .enabled = CFG_CAN0_EN, .mb = CFG_CAN0_MB },
    { .name = "CAN1_BODY", .bus = CFG_CAN1_BUS, .enabled = CFG_CAN1_EN, .mb = CFG_CAN1_MB },
    { .name = "CAN2_RSV", .bus = CFG_CAN2_BUS, .enabled = CFG_CAN2_EN, .mb = CFG_CAN2_MB },
};

/* 槽位身份/数量不得因裁剪改变：表长必须等于公开常量（未启用槽位是占位项）。 */
_Static_assert((sizeof(cfg_can_channels) / sizeof(cfg_can_channels[0])) ==
               (unsigned)CFG_CAN_COUNT,
               "cfg_can_channels slots must equal CFG_CAN_COUNT (trim = NULL, never delete rows)");
