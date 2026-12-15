/**
 * @file    board.h
 * @brief   板级装配入口（EVK / CVM0146）—— 工程 `main` 只认这三个函数
 *
 * @details 本头是**装配层对外的唯一门面**。工程侧 `main.c`（生成物）只写两行：
 *          @code
 *            if (board_init() != HAL_OK) { for (;;) { } }
 *            board_main();          // 不返回
 *          @endcode
 *          于是"初始化哪些外设、按什么顺序、主循环推什么"这些**装配知识**
 *          从 Python 模板字符串搬进了 C 代码 —— 编译器看得见、门禁测得到、
 *          评审读得到。原实现把 `hal_can_poll_all()` 写在 `projgen.py` 的
 *          `MAIN_TEMPLATE` 里，漏写一次就表现为"CAN 发两帧后再也发不出去"，
 *          而任何静态检查都覆盖不到那段字符串。
 *
 * @section BOARD_SCOPE 职责边界
 * | 属于 board | 不属于 board |
 * |---|---|
 * | HAL 三段初始化的**顺序**与失败停车 | 各外设的初始化细节（在 HAL 内部） |
 * | 板级接缝挂接（自检横幅、命令 sniffer） | 业务逻辑（→ `src/app/`） |
 * | 周期任务表的**顺序与开关** | 调度器（裸机只有主循环，RTOS 由内核调度） |
 * | 板级常量与硬件变体（并入 `cfg/platform/`） | 数据表本体（→ `src/cfg/`） |
 *
 * @note    **板名按硬件取**（`evk_cvm0146`），不按工程名取。同一块 EVK 上有
 *          `evk_app` 与将来的 `wb_verify` 两个工程，用工程名当板名会让"板"
 *          与"工程"两个维度混在一起（`evk_app` 目录正是这么空着的）。
 * @note    本层**不认镜像**：App 与 Boot 都调 @ref board_init，之后各自分流
 *          （App → `app_main`，Boot → `boot_main`），分流点写在工程 `main.c`。
 * @note    本层**不建第二套调度**：@ref board_task_poll 是被调用者，
 *          裸机由 `board_main` 的循环调用，RTOS 由业务任务调用。
 *
 * @author  binbina
 * @version V1.2.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | 1.0.0  | 2026-10-27 | binbina | 首版（T20a）：把三段初始化与主循环推进从 projgen 的 main 模板搬进 C 装配层 |
 * | V1.0.1 | 2026-10-27 | binbina | 按编码规范 8.5 修正版本号格式为 V主.次.修订（仅文件头注释，无功能变更） |
 * | V1.1.0 | 2026-10-28 | binbina | T06：对外暴露逐项/整轮耗时与超预算统计（`board_task_get_stats` / `board_loop_get_stats`），并把 `board_task_poll` 的"没有总预算"警告改成契约：有预算、只计数 |
 * | V1.2.0 | 2026-10-28 | binbina | codex 评审 P2：新增 `board_task_count()`；明确统计生命周期与**饱和语义**（原计数会回绕） |
 *
 * @ingroup board
 */
#ifndef BOARD_H
#define BOARD_H

#include "hal_comm.h"   /* hal_status_t —— 装配层只依赖状态码契约，不拉整个 hal.h */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup board 板级装配层
 * @brief 上电到"可跑业务"的装配顺序、周期任务表与失败定位
 * @{
 */

/**
 * @brief 板级初始化：HAL 三段 + 板级接缝挂接（**幂等**，重复调用返回 HAL_OK）
 *
 * @return 执行结果
 * @retval HAL_OK           全部步骤成功，可以进入业务
 * @retval 其它             第一个失败步骤的原始错误码（**原样透传**，不吞不改写）
 *
 * @note  **失败即不开放业务**：本函数返回非 `HAL_OK` 时，调用方不得继续
 *        调 @ref board_main 或创建业务任务 —— 半初始化的系统比不启动更难查。
 * @note  失败步骤名可通过 @ref board_init_failed_step 取到（供自检报告与
 *        将来的 Det 运行时错误记录使用）。成功时返回 `NULL`。
 * @note  本函数**自己调用** @ref hal_boot_report_hook(HAL_BOOT_STAGE_ASSEMBLY)，
 *        因为只有装配方知道"何时算装完"。漏掉这一步的现象是实测过的：
 *        shell 端口绑定了、banner 不出现，看起来像 shell 没接上。
 */
hal_status_t board_init(void);

/**
 * @brief 板级周期任务：按固定顺序推进一次（**非阻塞、有界**）
 *
 * @details 顺序由 `board_task.c` 的静态表决定，当前为：
 *          `切面（shell 收字节）` → `CAN poll` → `喂狗`。
 *          表里每项都受 `CONFIG_*` 门控，关闭的模块**不产生调用**，
 *          因此关闭配置下不会有残留引用（符号级可验）。
 *
 * @warning **不宣称可抢占**：本函数是"协作式推进"，各项内部都不得长阻塞。
 *          裸机下它就是主循环体；RTOS 下由**单个**业务任务调用 ——
 *          多任务并发调用会把同一份外设状态从两个上下文改坏。
 * @warning 单次调用**有**预算登记（逐项 + 整轮），但预算**只用于观测**：
 *          超了只把计数加一，不打断、不丢项、不改变顺序。裸机是协作推进，
 *          不存在"超时抢占"这回事；需要限时请在各子项内部做（如 CAN 的
 *          `HAL_CAN_RX_POLL_BUDGET`），不要指望本层。
 */
void board_task_poll(void);

/**
 * @brief 裸机主入口：`board_task_poll` 的无限循环（**不返回**）
 *
 * @note  只给裸机工程用。RTOS 工程在自己的任务里调 @ref board_task_poll 并
 *        用内核延时让出 CPU；本函数**不含**任何让出动作（裸机无调度器）。
 */
void board_main(void);

/**
 * @brief 取 `board_init` 第一个失败步骤的名字
 * @return 步骤名（静态字符串，如 `"hal_start"`）；未失败或尚未调用返回 `NULL`
 * @note  返回值只读、无需释放；用于自检报告与错误记录，不用于流程控制。
 */
const char *board_init_failed_step(void);

/**
 * @brief 单个周期任务的实测统计（只读快照，由 @ref board_task_get_stats 填充）
 *
 * @note  `last_us`/`max_us` 由 DWT 周期数换算，未初始化时基时为 0；
 * @note  `over` 只在主频标定成功后才增长：时基未初始化期间**不判**超预算
 *        （宁可少报，也不用错的比例报）。
 * @note  统计生命周期 = **自复位以来**，`runs`/`loops`/`over` 在 `UINT32_MAX`
 *        **饱和**（不回绕）：否则按每轮 ~60 µs 连续跑 68~81 h 就归零，
 *        会让"跑了很久"看起来像"刚起步"。`last_us`/`max_us` 是单次测量值，
 *        不随次数增长。
 *        统计值本身**不含任何打印或分配**，可高频读取。
 */
typedef struct {
    const char *name;      /**< 任务名（静态字符串，勿改） */
    uint32_t    budget_us; /**< 表里登记的每轮预算（微秒） */
    uint32_t    runs;      /**< 已执行的次数 */
    uint32_t    last_us;   /**< 最近一次耗时（微秒） */
    uint32_t    max_us;    /**< 历史最大耗时（微秒） */
    uint32_t    over;      /**< 超出预算的次数（只计数，不打断） */
} board_task_stat_t;

/**
 * @brief 整轮（一次 board_task_poll）统计
 */
typedef struct {
    uint32_t loops;     /**< 已推进的轮数 */
    uint32_t budget_us; /**< 整轮预算（微秒） */
    uint32_t last_us;   /**< 最近一轮耗时 */
    uint32_t max_us;    /**< 历史最大单轮耗时 */
    uint32_t over;      /**< 超出整轮预算的次数 */
} board_loop_stat_t;

/**
 * @brief 取任务表项数（供调用方判断自己的缓冲够不够）
 * @return 表项总数（编译期常量）
 * @note  与 @ref board_task_get_stats 配合：若返回值 == 上一次写入数，
 *        说明**可能**被截断，应显式提示而不是静默漏项。
 */
uint32_t board_task_count(void);

/**
 * @brief 取逐项统计
 * @param[out] out 输出数组（调用方提供）
 * @param[in]  max 数组容量（项）
 * @return 实际写入的项数（≤ @p max，也 ≤ 表项数）；@p out 为 NULL 时返回 0
 * @note   按下标顺序填充，下标即 `board_task.c` 表序 —— 可用 `name` 对照。
 */
uint32_t board_task_get_stats(board_task_stat_t *out, uint32_t max);

/**
 * @brief 取整轮统计
 * @param[out] out 输出结构（调用方提供；NULL 时不做任何事）
 */
void board_loop_get_stats(board_loop_stat_t *out);

/** @} */ /* end of defgroup board */

#ifdef __cplusplus
}
#endif

#endif /* BOARD_H */
