/**
 * @file    board_task.c
 * @brief   板级周期任务表（EVK / CVM0146）
 *
 * @details 本文件是**主循环体的唯一真源**。工程 `main.c` 只管调用
 *          @ref board_task_poll，不再知道"这一圈要推哪些外设"。
 *
 * @section BT_WHY 为什么把周期调用搬出 Python 模板
 * 原实现的周期调用写在 `scripts/projgen.py` 的 `MAIN_TEMPLATE` 字符串里：
 * ```text
 * hal_aspect_task_hook();
 * #if defined(CONFIG_CAN)
 * hal_can_poll_all();          ← 这一句曾漏掉
 * #endif
 * hal_wdg_task();
 * ```
 * 漏写一次的实测后果：CAN 两个邮箱各占一次后 `can send` 永远返回 `TX_FULL`
 * （`tx_done` 不增）、`can recv` 一帧收不到 —— 现象像"驱动坏了"，实际是
 * 装配段少了一个周期调用。**那段字符串编译器看不见、门禁测不到、评审读不到。**
 *
 * @section BT_ORDER 顺序不是随意的
 * 1. **切面**（shell 收字节/命令分发）放最前：先让交互可用，后面的故障
 *    才有人能看见；
 * 2. **CAN poll** 居中：TX 确认、RX 分发、超时回收都在这里推进，它决定
 *    "发出去没有"，比喂狗更需要及时；
 * 3. **喂狗**放最后：喂狗是"证明这一圈活下来了"，放在会耗时的项之后才有意义
 *    —— 放在最前就变成了"还没干活就先报平安"。
 *
 * @warning 表中每项都**不得长阻塞**：本函数是协作式推进，不是抢占式调度。
 *          某一项阻塞多久，后面所有项就被推迟多久。
 * @note  `CONFIG_*` 门控在**表项级**：关闭的模块连函数名都不出现在镜像里
 *        （`accept_image` 的 absent 规则据此验证裁剪）。
 *
 * @author  binbina
 * @version V1.11.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | 1.0.0  | 2026-10-27 | binbina | 首版（T20a/T06）：周期调用由 projgen 模板改为 C 静态表，顺序与开关集中于此 |
 * | V1.0.1 | 2026-10-27 | binbina | 按编码规范 8.5 修正版本号格式为 V主.次.修订（仅文件头注释，无功能变更） |
 * | V1.1.0 | 2026-10-27 | binbina | **新增周期项 `canif`**（T05/T07）：表里多一行 `CanIf_MainFunction()`，排在 `can` 之后 —— 本圈的确认已由 `hal_can_poll_all` 上抛，这里兜底排空"确认链没带出来"的积压；顺序反了会晚一圈 |
 * | V1.2.0 | 2026-10-28 | binbina | T06：每项登记**每轮预算**并用 DWT 逐项计量（`runs/last/max/over`），另记整轮耗时与总预算。超预算**只计数不打断**——先让"这圈慢了"可见，再谈策略 |
 * | V1.3.0 | 2026-10-28 | binbina | **新增周期项 `com`**（T11 第一片）：排在 `canif` 之后。Com 的发送经 PduR→CanIf，本圈的确认已在上一步排空；接收超时只看时刻，与顺序无关 |
 * | V1.4.0 | 2026-10-28 | binbina | 评审修复：预算标定失败时不再退化为 1 并永久锁死，改为"保持未标定、本圈不判超预算、下圈重试"。原写法若 poll 早于 hal_systick_init 一次，全部预算判据会恒超而 µs 打印仍正常，极难定位 |
 * | V1.5.0 | 2026-10-28 | binbina | codex 评审 P2：① `runs`/`loops`/`over` 改为**饱和**（原来按 68~81 h 归零，会让"跑了很久"看成"刚起步"）；② 新增 `board_task_count()` 供命令面判断是否截断（原 `n == max` 时无法区分"刚好装满"与"漏项"） |
 * | V1.6.0 | 2026-10-28 | binbina | **新增周期项 `selftest`**（CONFIG_SELFTEST）：排最后——它观测的是"这一圈其余任务都跑完之后"的时刻，排前面就测不到别人的长耗时 |
 * | V1.7.0 | 2026-10-29 | binbina | T29a：新增 `iohwab`（10 ms 采样）与 `rte_lease`（`Rte_MainFunction`）；顺序固定 `iohwab → rte_lease → rte_body` —— 采样必须先于任务入口复制，租期扫描必须先于提交（合同 L6/L8） |
 * | V1.8.0 | 2026-11-01 | binbina | T14b：新增周期项 `cantp`（`CantpBcm_MainFunction`，预算 40 µs），排 `canif` 之后——本圈确认已上抛，适配器在此推进核心与 echo；尚未上板验证 |
 * | V1.9.0 | 2026-11-01 | binbina | T16a：在 cantp 后登记 UDS；最大间隔 5 ms |
 * | V1.10.0 | 2026-11-01 | binbina | **切换 UDS 实现**：`UdsBcm_MainFunction` → `UdsRefBcm_MainFunction`（参考栈移植），预算仍 60 µs。排 `cantp` 之后不变——本圈 TP 已上抛，适配器在此推进核心与 echo |
 * | V1.10.1 | 2026-11-02 | binbina | 仅注释：给 `iohwab` 的 10 µs 预算补"当前不具判别力"的说明（该段曾被重复粘贴两遍，本次去重）。无功能变更 |
 * | V1.11.0 | 2026-11-02 | binbina | T17：新增周期项 `nvm`（Fee 先于 NvM），排 `rte_body` 之后、`selftest` 之前——软实时不挡报文时序，且不破坏心跳"全轮已跑完"语义；include 归位到文件头；整轮预算注释合计 330→360 µs |
 * | V1.11.1 | 2026-11-03 | binbina | 双网 EVK 测试配置与装配 |
 *
 * @ingroup board
 */

#include <stddef.h>     /* NULL —— 统计接口的空指针判据（不依赖上层头间接带入） */

#include "board.h"
#include "autoconf.h"
#include "hal.h"        /* hal_aspect_task_hook —— 切面周期钩子（无 shell 时为空实现） */
#include "hal_systick.h" /* DWT 周期计数：逐项/整轮耗时测量（T06） */
#if defined(CONFIG_CAN)
#include "hal_can.h"    /* hal_can_poll_all —— TX 确认 / RX 分发 / 超时回收 */
#endif
#if defined(CONFIG_WDG)
#include "hal_wdg.h"    /* hal_wdg_task —— 周期喂狗（缺它每 1s 复位一次） */
#endif
#if defined(CONFIG_CANIF)
#include "canif.h"      /* CanIf_MainFunction —— FIFO 兜底排空 */
#endif
#if defined(CONFIG_CANTP)
#include "cantp_port_bcm.h"
#endif
#if defined(CONFIG_UDS_REF)
#include "uds_ref_bcm.h"
#endif
/* ★ 守卫必须与**使用点**一致（周期表项只受 CONFIG_BOOTLOADER 约束）：
 *   套在 CONFIG_UDS_REF 里时，UDS 关闭的配置下 `BootConfirm_Poll` 未声明，
 *   编译报 C2065 + C2099（"初始值设定不是常量"是同一个根因的连带症状）。
 *   与 board_init.c 的 boot_report.h 属同一类缺陷：**声明域要覆盖使用域**。 */
#if !defined(CONFIG_BOOTLOADER)
#include "boot_confirm.h"    /* BootConfirm_Poll —— 试运行确认（App 专用） */
#endif
#if defined(CONFIG_COM)
#if defined(BCM_F2_TEST_ROUTES)
#include "board_f2.h"
#endif
#include "com.h"        /* Com_MainFunction —— 周期/事件发送与接收超时 */
#endif
#if defined(CONFIG_IOHWAB)
#include "iohwab.h"           /* IoHwAb_MainFunction —— 本地采样推进 */
#endif
#if defined(CONFIG_RTE)
#include "rte_ext.h"          /* rte_task_body —— RTE 任务入口（生成物） */
#endif
#if defined(CONFIG_SELFTEST)
#include "board_selftest.h"   /* board_selftest_task —— 心跳/按键/ADC */
#endif
#if defined(CONFIG_NVM)
#include "nvm.h"              /* Nvm_MainFunction —— 块表作业推进 */
#include "nvm_cfg.h"          /* nvm —— NvM 顶层对象 */
#include "fee.h"              /* Fee_MainFunction —— 扇区/GC 推进 */
#include "fee_cfg.h"          /* fee —— Fee 顶层对象 */
#endif

/** @brief 一个周期任务：名字（诊断用）+ 动作（非阻塞、无参数）+ 每轮预算 */
typedef struct {
    const char *name;       /**< 任务名（静态字符串，也用于命令面输出） */
    void      (*run)(void); /**< 动作；返回即代表本次推进完成 */
    uint32_t   budget_us;   /**< 单次调用预算（微秒）；超了只计数，不打断 */
} board_task_entry_t;

/**
 * @brief 周期任务表（**唯一真源**，顺序即执行顺序）
 *
 * @note 加一项 = 加一行。新增周期动作请登记在这里，**不要**改 `main.c` 模板、
 *       也不要在别处再开一个循环 —— 两个循环意味着两份节奏，故障时无法对齐时间线。
 */
#if defined(CONFIG_NVM)
/**
 * @brief 推进 Fee 与 NvM（每圈一次，软实时）
 *
 * @note Fee 必须先于 Nvm：NvM 的作业最终要落到 Fee 的扇区上，Fee 没起来时
 *       NvM 会在"无有效扇区"的状态上空转，看起来像卡住。
 * @note Fee 判定 ERROR 后不再推进 NvM —— 存储层已坏时继续下发作业，
 *       只会在错误状态上叠错误，把最初的原因冲掉。
 */
static void board_nvm_poll(void)
{
    Fee_MainFunction(&fee);
    if (Fee_GetStatus(&fee) != FEE_STATUS_ERROR) { Nvm_MainFunction(&nvm); }
}
#endif
static const board_task_entry_t s_board_tasks[] = {
    { "aspect", hal_aspect_task_hook, 150U },   /* 切面：shell 收字节 / 命令分发 */
#if defined(CONFIG_CAN)
    { "can",    hal_can_poll_all,      60U },   /* CAN：TX 确认 / RX 分发 / 超时回收 */
#endif
#if defined(CONFIG_CANIF)
    /* 必须在 can 之后：本圈的确认已由 hal_can_poll_all 上抛，
     * CanIf 在这里兜底排空"确认链没带出来"的积压（顺序反了会晚一圈）。 */
    { "canif",  CanIf_MainFunction,    60U },
#endif
#if defined(CONFIG_CANTP)
    { "cantp",  CantpBcm_MainFunction,  40U },
#endif
#if defined(CONFIG_UDS_REF)
    { "uds",    UdsRefBcm_MainFunction,   60U },
#endif
#if !defined(CONFIG_BOOTLOADER)
    /* 试运行确认：到点后把本槽 PENDING 写回 CONFIRMED */
    { "confirm", BootConfirm_Poll,         10U },
#endif
#if defined(CONFIG_COM)
    /* 排在 canif 之后：本圈的 TX 确认与 RX 分发已经处理完，Com 再决定
     * "下一帧什么时候发"；它对调用节奏不敏感（绝对时刻调度）。 */
#if defined(BCM_F2_TEST_ROUTES)
    { "f2", BoardF2_Run, 120U },
#endif
    { "com",    Com_MainFunction,     120U },
#endif
#if defined(CONFIG_IOHWAB)
    /* 本地采样：必须在 rte_body 之前 —— 任务入口要复制"本轮"的样本，
     * 排在后面就只能读到上一轮的（表现得像"按键慢一拍"）。 */
    /* ⚠ 预算 10 µs 低于当前实测开销（常态 11 µs / 峰值 42 µs），所以 `over` 会
     *   **恒等于调用次数** —— 这条监控目前不具判别力。
     *   暂不调整数值（2026-11-02 裁定）：本板**未装 I2C 扩展器件**，`cfg_io` 里
     *   只有 1 个 ADC 资源、无 PCA9555/RS2260，所以 42 µs 是"14 项信号遍历 +
     *   ADC 采样"，**不含任何总线事务**，此刻标定没有意义。
     *   等这些器件到位后按"遍历 + 最坏一次事务"重新标定（I2C 100 kHz 下单字节
     *   事务约 90 µs，届时量级在 120 µs 而非 10 µs）。
     *   ⇒ **标定前，`task` 输出里 `iohwab over` 的增长不代表退化，不要据此报警** */
    { "iohwab",       IoHwAb_MainFunction, 10U },
#endif
#if defined(CONFIG_RTE)
    /* 租期扫描必须在 rte_body **之前**：OVERRIDE 到期后要先被判定失效、
     * 把端口标脏，本圈的 TaskEnd 才会把帧回落到 APP 值。
     * 顺序反了的表现是"覆盖到期了但总线一直停在覆盖值"（板级踩过）。 */
    { "rte_lease", Rte_MainFunction,   50U },
    /* 排在 com 之后：本圈的 RX 已分发、TX 确认已回收，RTE 再采快照、
     * 提交意图。它**不拥有自己的物理周期**（表里只有预算，没有周期字段），
     * 每圈跑一次；"多久提交一次"由业务 runnable 的写入频率决定。 */
    { "rte_body", rte_task_body,      150U },
#endif
#if defined(CONFIG_NVM)
    /* 排业务之后、心跳之前：NvM 是软实时，本轮的采样与提交已完成，
     * 晚一圈写入无感；排在通信前面则会让 Flash 擦除挡住报文时序。
     * 必须排在 selftest 之前 —— 心跳要反映"其余任务都跑完"的时刻。
     *
     * ⚠ 预算 30 µs 只覆盖**空转**（状态机看一眼就走）。写入时单扇区擦除是
     *   硬件级操作，毫秒量级，那一圈**必然超预算** —— 这是设计特性，不是退化。
     *   判别方法：`over` 与写入次数同量级属正常；空转期也超才是问题。
     *   实测值待台架回填（本轮无硬件，不编数）。 */
    { "nvm",    board_nvm_poll,        30U },
#endif
#if defined(CONFIG_SELFTEST)
    /* 排最后：心跳要反映"其余任务都跑完之后"的时刻。排前面就测不到别人的长耗时
     * （心跳本身几乎不耗时，几微秒，不会掩盖问题）。 */
    { "selftest", board_selftest_task, 50U },
#endif
#if defined(CONFIG_WDG)
    { "wdg",    hal_wdg_task,          60U },   /* 看门狗：周期喂狗 */
#endif
};

#define BOARD_TASK_NUM  ((uint32_t)(sizeof(s_board_tasks) / sizeof(s_board_tasks[0])))

/**
 * @brief 整轮预算（微秒）：各项预算之和 + 40 % 余量
 *
 * @details 显式常量而不是"运行时求和"：表变了要**有人重新想一遍**总预算，
 *          而不是默默跟着涨。当前表项预算合计 360 µs（含 nvm 30 µs）；实测空闲
 *          整轮 57~67 µs，故仍取 400 µs（≈6×）——超过它说明这圈真的慢了
 *          （或刚敲过命令、正在擦 Flash）。
 * @note    这个数只用于"这圈是否超预算"的观测，**不构成调度保证**：
 *          裸机是协作推进，超了也不会有任何抢占或丢弃。
 * @note    **敲命令本身就是重活**：`task` 约 300 B 输出、115200 下要 26 ms，
 *          分摊到多圈 ⇒ `aspect` 会到 ~925 µs、`over` 增长。看到 over 时先
 *          回想刚才是否敲过命令，别急着当缺陷。
 */
#define BOARD_LOOP_BUDGET_US  (400U)

/** @brief 逐项统计（与 s_board_tasks 一一对应；下标即表序） */
static uint32_t s_task_runs[BOARD_TASK_NUM];
static uint32_t s_task_last_cyc[BOARD_TASK_NUM];
static uint32_t s_task_max_cyc[BOARD_TASK_NUM];
static uint32_t s_task_over[BOARD_TASK_NUM];

/** @brief 整轮统计 */
static uint32_t s_loop_count;
static uint32_t s_loop_last_cyc;
static uint32_t s_loop_max_cyc;
static uint32_t s_loop_over;

/**
 * @brief 每 µs 的周期数（首次 poll 时从 HAL 取主频算出；0 = 尚未标定）
 * @note  不在每圈做除法：只有标定这一步用主频，之后全是乘法比较。
 */
static uint32_t s_cyc_per_us;

/** @brief 把 µs 预算换成周期数 */
static uint32_t budget_cycles(uint32_t budget_us)
{
    return budget_us * s_cyc_per_us;
}

void board_task_poll(void)
{
    uint32_t i;
    uint32_t loop_start;
    uint32_t start;
    uint32_t used;
    uint32_t hz;

    if (s_cyc_per_us == 0U) {
        /* 主频只在标定成功时才写入。**标定失败不能退化成 1 并永久锁死** ——
         * 那会让所有预算判据恒超（used > budget×1），而打印出来的 µs 又是对
         * 的（cycles_to_us 现算主频），现象极难查。
         * 因此：hz 未知就保持 0，本圈不判超预算，下一圈再试。 */
        hz = hal_systick_core_hz();
        if (hz >= 1000000U) {
            s_cyc_per_us = hz / 1000000U;
        }
    }

    loop_start = hal_systick_cycles();

    for (i = 0U; i < BOARD_TASK_NUM; i++) {
        start = hal_systick_cycles();
        s_board_tasks[i].run();
        used = hal_systick_cycles() - start;

        /* 饱和而非回绕：回绕会让"跑了很久"看起来像"刚起步"，
         * 而这类计数的用途正是判断"是否长期异常"。 */
        if (s_task_runs[i] < 0xFFFFFFFFU) {
            s_task_runs[i]++;
        }
        s_task_last_cyc[i] = used;
        if (used > s_task_max_cyc[i]) {
            s_task_max_cyc[i] = used;
        }
        if ((s_cyc_per_us != 0U) && (used > budget_cycles(s_board_tasks[i].budget_us))
            && (s_task_over[i] < 0xFFFFFFFFU)) {
            s_task_over[i]++;       /* 只计数：不打断、不丢项、不改顺序 */
        }
    }

    used = hal_systick_cycles() - loop_start;
    if (s_loop_count < 0xFFFFFFFFU) {
        s_loop_count++;
    }
    s_loop_last_cyc = used;
    if (used > s_loop_max_cyc) {
        s_loop_max_cyc = used;
    }
    if ((s_cyc_per_us != 0U) && (used > budget_cycles(BOARD_LOOP_BUDGET_US))
        && (s_loop_over < 0xFFFFFFFFU)) {
        s_loop_over++;
    }
}

uint32_t board_task_count(void)
{
    return BOARD_TASK_NUM;
}

uint32_t board_task_get_stats(board_task_stat_t *out, uint32_t max)
{
    uint32_t i;
    uint32_t n;

    if (out == NULL) {
        return 0U;
    }
    n = (BOARD_TASK_NUM < max) ? BOARD_TASK_NUM : max;
    for (i = 0U; i < n; i++) {
        out[i].name      = s_board_tasks[i].name;
        out[i].budget_us = s_board_tasks[i].budget_us;
        out[i].runs      = s_task_runs[i];
        out[i].last_us   = hal_systick_cycles_to_us(s_task_last_cyc[i]);
        out[i].max_us    = hal_systick_cycles_to_us(s_task_max_cyc[i]);
        out[i].over      = s_task_over[i];
    }
    return n;
}

void board_loop_get_stats(board_loop_stat_t *out)
{
    if (out == NULL) {
        return;
    }
    out->loops     = s_loop_count;
    out->budget_us = BOARD_LOOP_BUDGET_US;
    out->last_us   = hal_systick_cycles_to_us(s_loop_last_cyc);
    out->max_us    = hal_systick_cycles_to_us(s_loop_max_cyc);
    out->over      = s_loop_over;
}

void board_main(void)
{
    for (;;) {
        board_task_poll();
        /* 本循环**不睡**：裸机没有可让出的调度器。RTOS 工程在自己的任务里
         * 调 board_task_poll 并用 vTaskDelay 让出 CPU（见工程 main.c 模板）。 */
    }
}
