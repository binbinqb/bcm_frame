/**
 * @file    board_selftest.h
 * @brief   框架自检：心跳 / 按键 / ADC 周期采样（验证调度稳定性，不含业务语义）
 *
 * @details 本模块**不实现任何车身功能**，只为回答一个问题：
 *          "这套分层框架（HAL → CanIf → PduR → Com + 装配表）能不能持续稳定地跑"。
 *          判定不靠感觉，靠四个可观测的量：
 *
 * | 观测项 | 回答什么问题 |
 * |---|---|
 * | **轮间隔最大/最小值** | **主循环本身的停顿**（最直接的量，微秒级粒度） |
 * | 心跳翻转 + 间隔最大/最小值 | 500 ms 粒度的长期一致性（能跨 shell 命令观察） |
 * | 心跳「迟到」次数 | 有没有出现过 > SELFTEST_BEAT_LATE_MS 的停顿 |
 * | ADC 单次采样最大耗时 | 慢外设有没有拖垮整轮（这是压测的核心指标） |
 * | 按键确认次数 | 输入通路活着，且可人工清零统计、反复测 |
 *
 * @section SELFTEST_WHY_PERIOD 为什么"轮间隔"比"心跳间隔"更重要
 * 心跳是 500 ms 一次，若一次 300 ms 的停顿刚好落在两次心跳**之间**，
 * 心跳间隔仍是 500 ms —— 停顿被完全掩盖。轮间隔（相邻两次调用的时间差）
 * 是微秒级粒度，任何一次停顿都会直接抬高 `period_us_max`。
 * 两者互补：轮间隔抓"尖峰"，心跳是"长期还活着"的粗粒度佐证。
 *
 * @section SELFTEST_WHY_LED 为什么用心跳而不是靠 shell
 * shell 单命令往返 117~128 ms（逐字符回显），既慢又会反过来干扰被测对象。
 * LED 翻转零成本、不占 UART，肉眼或示波器直接看 —— 框架死了灯就不闪。
 *
 * @section SELFTEST_ABS_TIME 时刻一律用绝对时间
 * 心跳与采样都用 `hal_systick_ms()` 的绝对时刻推进（`next += period`），
 * 不是"每 N 轮做一次"：整轮耗时 57~68 µs 会随负载变化，
 * 用轮数计数会让周期跟着漂。与 `com.c` 的调度口径保持一致。
 *
 * @note  故障注入（ADC 失败、按键抖动）都只**计数**，不阻塞、不停机 ——
 *        自检模块自己不能成为不稳定源。
 * @warning 仅在 `CONFIG_SELFTEST=y` 时编译；产品化时关掉，不留符号。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-28 | binbina | 初版：心跳（LED_R）、按键（BTN1，20 ms 去抖）、ADC（POT1，50 ms 采样）；绝对时刻调度，统计不含业务语义 |
 * | V1.1.0 | 2026-10-28 | binbina | codex 评审：① 新增**轮间隔**统计（`period_us_max/min` + `stall`）——500 ms 粒度的心跳抓不到落在两次心跳之间的停顿；② 新增 `board_selftest_clear()`；③ 修正两处合同：ADC **初始化**失败由 `Hal_Init` 处理（本模块只负责运行期读取失败计数），clear 之后**不保证** `stall` 归零（已与命令文档统一） |
 *
 * @ingroup board
 */
#ifndef BOARD_SELFTEST_H
#define BOARD_SELFTEST_H

#include <stdbool.h>
#include <stdint.h>

#include "hal_comm.h"   /* hal_status_t / HAL_OK（hal_types.h 里没有状态码） */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 自检统计（只读快照，由 @ref board_selftest_get_stats 填充）
 *
 * @note 生命周期 = 自复位或按键清零以来；累计项在 `UINT32_MAX` **饱和**不回绕
 *       （回绕会让"跑了很久"看起来像"刚起步"，与 board_task 的计数口径一致）。
 */
typedef struct {
    uint32_t loops;         /**< 本模块被调用次数（≈ 主循环轮数） */
    uint32_t beats;         /**< 心跳翻转次数 */
    uint32_t beat_gap_max;  /**< 相邻心跳最大间隔（ms）；0 = 还没形成第二次 */
    uint32_t beat_gap_min;  /**< 相邻心跳最小间隔（ms）；0 = 还没形成第二次 */
    uint32_t beat_late;     /**< 心跳晚于 SELFTEST_BEAT_LATE_MS 的次数（>0 说明有停顿） */
    uint32_t keys;          /**< 按键确认按下次数（BTN1） */
    uint32_t clears;        /**< 统计被按键清零的次数 */
    uint32_t adc_ok;        /**< ADC 成功采样次数 */
    uint32_t adc_err;       /**< ADC 失败次数（不阻塞，只计数） */
    uint32_t adc_us_max;    /**< 单次 ADC 采样的最大耗时（us）—— 慢外设压测核心指标 */
    uint32_t period_us_max; /**< **相邻两次调用的最大间隔**（us）—— 主循环停顿的直接证据 */
    uint32_t period_us_min; /**< 相邻两次调用的最小间隔（us）；0 = 还没形成第二次 */
    uint32_t stall;         /**< 轮间隔超过 SELFTEST_STALL_US 的次数（主循环被卡） */
    uint32_t long_gap;      /**< 间隔超出 DWT 量程（>30 s）的次数：**该拍测量无效**
                                 （DWT 差值会折叠成小值，不处理会把长阻塞记成正常） */
    uint16_t adc_raw;       /**< 最后一次 ADC 原始值（12-bit） */
    uint16_t adc_raw_min;   /**< 观测到的原始值下限 */
    uint16_t adc_raw_max;   /**< 观测到的原始值上限 */
} board_selftest_stat_t;

/**
 * @brief 初始化：清统计、把心跳灯置于灭、记录起始时刻
 * @return 恒为 HAL_OK（本函数不做可能失败的动作）
 * @note  **ADC 初始化失败与本模块无关**：`hal_adc_init()` 在 `Hal_Init()` 里调用，
 *        它失败会让整个 `board_init()` 停住（见 `hal_lifecycle.c`），根本到不了这里。
 *        本模块只负责**运行期**读取失败（`adc_err`）。合同不能承诺"初始化失败仍继续启动" ——
 *        那需要改整条启动链，单独吞掉本函数的返回值没用。
 * @pre   `hal_dio_init` / `hal_adc_init` 已完成（由装配表保证）。
 */
hal_status_t board_selftest_init(void);

/**
 * @brief 周期推进：心跳翻转、按键去抖、ADC 到点采样
 * @note  非阻塞、有界；里面**没有**任何等待循环。ADC 本身是阻塞式单次转换
 *        （本平台走软件触发单槽），耗时会记入 `adc_us_max`。
 */
void board_selftest_task(void);

/**
 * @brief 取统计快照
 * @param[out] out 输出结构（NULL 时不做任何事）
 */
void board_selftest_get_stats(board_selftest_stat_t *out);

/**
 * @brief 清观测数据（等价于按 BTN1），保留 `loops` / `keys` / `clears`
 * @note  **它不能给出"干净的零 stall"**：clear 自己的回复（已压到 9 字节）经 shell
 *        tx ring 分片发送，仍会污染几十圈。实测 clear 后静置 10 s 仍累计 21 次 stall。
 *        所以 `stall` 的**唯一可信读数是"上电后第一条 `stab`"**；clear 只用于
 *        清掉历史、观察趋势。这条与 `board_selftest_cmd.c` 的说明必须保持一致。
 * @note  清零保留 `loops` / `keys` / `clears`。
 */
void board_selftest_clear(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_SELFTEST_H */
