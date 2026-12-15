/**
 * @file    board_selftest_cmd.c
 * @brief   自检命令：`stab` —— 心跳/按键/ADC 的稳定性快照
 *
 * 用法：
 * @code
 * > stab
 * stab: loops=1234567 beats=41 gap=500/500ms late=0
 * stab: key presses=0 clears=0
 * stab: adc ok=24691 err=0 us_max=8 raw=2048 range=[2048..2049]
 * @endcode
 *
 * @section SELFTEST_CMD_HOWTO 怎么用这四行判断"框架稳不稳"
 *
 * | 看什么 | 稳定 | 不稳（要查） |
 * |---|---|---|
 * | `period=a/b` | a ≈ b ≈ 60 µs，`stall=0` | max 突然变大 ⇒ **主循环被卡**（这条最灵敏） |
 * | `late` | **0** | >0 ⇒ 出现过 > 520 ms 的停顿，先查 `task` 的 max_us |
 * | `adc err` | **0** | >0 ⇒ ADC 采样失败，查通道配置或转换超时 |
 * | `adc us_max` | 个位数 µs | 突然变大 ⇒ ADC 阻塞，或总线被别的任务占住 |
 * | `raw` / `range` | 旋转电位器时两者跟着变 | 不变 ⇒ 采样通路断了（或电位器没接） |
 *
 * @note  按 BTN1 或 `stab clear`：清观测数据（`loops`/`keys`/`clears` 保留）。
 * @section SELFTEST_CMD_CLEAN 怎么读到"干净"的数
 * **`stab` 命令本身会污染它自己的统计**：一条命令约 200 字节输出，115200 下 ~17 ms，
 * 经 shell 的 tx ring 分片发送，摊到多圈会把 `period_us_max` 抬到 ~900 µs、
 * `stall` 一次涨几十。这不是框架不稳，是"观测行为影响被观测量"。
 *
 * 因此只有两个读数是有意义的：
 *   1. **上电后第一条 `stab`** —— 此时还没有任何 shell 交互，`stall` 应为 **0**、
 *      `period_max` 应为 **100 µs 量级**（实测 52/110）。这是框架的真实基线。
 *   2. 之后的任何一次读取，`stall` 都已被前一次输出污染，**只能看趋势不能看绝对值**。
 *
 * `stab clear` 用来把累计值清掉重新观察，但它自己的回复（已压到 9 字节）
 * 仍会造成少量污染 —— 判据上不要指望 clear 之后 `stall` 一定归 0。
 * @note  纯文本输出、不分配内存；只读统计，不改被测状态。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初版：`stab` 命令，输出心跳抖动/迟到、按键、ADC 耗时与原始值范围 |
 *
 * @ingroup board
 */

#include "board_selftest.h"
#include "sh.h"

#include <stdint.h>
#include <string.h>

static int cmd_stab(int argc, char *argv[])
{
    board_selftest_stat_t s;

    if ((argc >= 2) && (argv != NULL) && (strcmp(argv[1], "clear") == 0)) {
        board_selftest_clear();
        /* ★ 输出必须**尽可能短**：shell 走 tx ring 分片发送，一条 60 字节的回复
         *   会摊到几十圈里，把 period_us_max 抬到 ~700 µs、stall 一次涨 20+，
         *   等于"为了清零而制造新的污染"。9 字节已是最小可用提示。 */
        hal_sh_print("ok\r\n");
        return 0;
    }

    board_selftest_get_stats(&s);

    hal_sh_print("stab: period=%u/%uus stall=%u long=%u   <- 主循环停顿（微秒级）\r\n",
                 (unsigned int)s.period_us_min, (unsigned int)s.period_us_max,
                 (unsigned int)s.stall, (unsigned int)s.long_gap);
    hal_sh_print("stab: loops=%u beats=%u gap=%u/%ums late=%u\r\n",
                 (unsigned int)s.loops, (unsigned int)s.beats,
                 (unsigned int)s.beat_gap_min, (unsigned int)s.beat_gap_max,
                 (unsigned int)s.beat_late);
    hal_sh_print("stab: key presses=%u clears=%u\r\n",
                 (unsigned int)s.keys, (unsigned int)s.clears);
    hal_sh_print("stab: adc ok=%u err=%u us_max=%u raw=%u range=[%u..%u]\r\n",
                 (unsigned int)s.adc_ok, (unsigned int)s.adc_err,
                 (unsigned int)s.adc_us_max, (unsigned int)s.adc_raw,
                 (unsigned int)s.adc_raw_min, (unsigned int)s.adc_raw_max);
    return 0;
}

HAL_SH_EXPORT_CMD(stab, cmd_stab, "stab -- heartbeat/key/adc stability snapshot");
