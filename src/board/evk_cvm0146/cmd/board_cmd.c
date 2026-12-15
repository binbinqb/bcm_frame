/**
 * @file    board_cmd.c
 * @brief   装配层 Shell 命令：`task` —— 每轮预算与逐项耗时
 *
 * 用法：
 *   task            打印整轮统计 + 逐项耗时（runs/last/max/budget/over）
 *
 * @section BOARD_CMD_WHY 为什么这个命令属于装配层
 * 周期表在 `board_task.c`，只有它知道"这一圈推了哪几项、预算多少"。
 * 把统计打印放到 HAL 或某个外设命令里，会逼着它们认识装配顺序 ——
 * 那是 board 的知识，不是外设的。
 *
 * @note  纯文本输出，不分配内存（工程 Heap_Size=0x100，任何 malloc 必失败）。
 * @note  只读统计，不改任何状态；可在运行中随时敲。
 *
 * 示例输出：
 * @code
 * > task
 * task: loop loops=347177 last=64us max=996us budget=400us over=0
 * task: aspect runs=347177 last=36us max=961us budget=150us over=0
 * task: can    runs=347177 last=10us max=13us budget=60us over=0
 * task: canif  runs=347177 last=10us max=19us budget=60us over=0
 * task: com    runs=347177 last=4us  max=7us  budget=120us over=0
 * task: backlog -> 'can diag <ch>' / 'canif stat'（本命令只报时间，不报队列）
 * @endcode
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初版：`task` 命令（整轮 + 逐项耗时/预算/超限） |
 * | V1.1.0 | 2026-10-28 | binbina | codex 评审 P2：① 用 `board_task_count()` 判断表项是否超过缓冲，超出时显式提示"还有 N 项未显示"（原来静默漏项）；② 示例输出的预算值更新为实测后的真实值 |
 *
 * @ingroup board
 */

#include "board.h"
#include "sh.h"

#include <stdint.h>

/** @brief 逐项统计的最大打印条数（表最多这么多项；多了只说明表改大了） */
#define BOARD_CMD_MAX_TASKS  (12U)

static int cmd_task(int argc, char *argv[])
{
    board_task_stat_t tasks[BOARD_CMD_MAX_TASKS];
    board_loop_stat_t loop;
    uint32_t n;
    uint32_t i;

    (void)argc;
    (void)argv;

    board_loop_get_stats(&loop);
    hal_sh_print("task: loop loops=%u last=%uus max=%uus budget=%uus over=%u\r\n",
                 (unsigned int)loop.loops, (unsigned int)loop.last_us,
                 (unsigned int)loop.max_us, (unsigned int)loop.budget_us,
                 (unsigned int)loop.over);

    n = board_task_get_stats(tasks, BOARD_CMD_MAX_TASKS);
    /* 表项可能多于本命令的缓冲：**必须说出来**。静默漏项会让人以为
     * "就这几项"，而漏掉的那项恰好可能是超预算的那个。 */
    if (board_task_count() > n) {
        hal_sh_print("task: !! 表有 %u 项，本命令只显示 %u 项（BOARD_CMD_MAX_TASKS=%u）\r\n",
                     (unsigned int)board_task_count(), (unsigned int)n,
                     (unsigned int)BOARD_CMD_MAX_TASKS);
    }
    for (i = 0U; i < n; i++) {
        hal_sh_print("task: %-6s runs=%u last=%uus max=%uus budget=%uus over=%u\r\n",
                     tasks[i].name, (unsigned int)tasks[i].runs,
                     (unsigned int)tasks[i].last_us, (unsigned int)tasks[i].max_us,
                     (unsigned int)tasks[i].budget_us, (unsigned int)tasks[i].over);
    }

    /* 本命令只回答"这圈花了多久"；队列积压在各模块自己的命令里，
     * 硬塞进来会让装配层变成"什么都知道"的上帝对象。 */
    /* 观测本身有代价：本命令的输出走 UART，会在 `aspect` 里摊成几十圈 ~900 µs，
     * 使 over 增长。把这句话印在结尾，省得下一个人把"看统计"当成"统计变差"。 */
    hal_sh_print("task: backlog -> 'can diag <ch>' / 'canif stat'; "
                 "note: printing costs ~0.9 ms/loop while draining\r\n");
    return 0;
}

HAL_SH_EXPORT_CMD(task, cmd_task, "task -- per-round budget and per-task timing");
