/**
 * @file    det.c
 * @brief   开发期错误记录（Det）实现：有界环形缓冲 + 临界区保护
 *
 * @details 设计依据与能力边界见 @ref det.h。本文件只说明实现层面的两个取舍：
 *
 * @section DET_IMPL_CRIT 临界区只包住"改状态"的那几行
 *
 *          取时基 @ref hal_systick_ms 放在临界区**外**：它只读一个 32 位变量
 *          （Cortex-M4 上对齐单次读是原子的），没有必要占着关中断的时间。
 *          临界区内只有"取槽位 → 写字段 → 推进指针 → 更新计数"，
 *          时长与记录条数无关，是常数级。
 *
 * @section DET_IMPL_RING 环形索引不用取模
 *
 *          `s_head` 用"到顶归零"而不是 `% 容量`：容量来自 Kconfig，不保证是 2 的幂，
 *          而除法/取模在 M4 上要走软件例程。归零判断只有一次比较。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-02 | binbina | 首版：环形记录 + 临界区 + 统计；无 Init，静态零态即合法 |
 *
 * @ingroup bsw_diag
 */

#include "det.h"

#include <stddef.h>

#include "autoconf.h"
#include "hal_irq.h"
#include "hal_systick.h"

/* 本文件只在 CONFIG_DET=y 时被源清单编入（halmodel 的 BSW_MODULES 门控）。
 * 若配置关了却仍然编到本文件，说明源清单门控失效 —— 这时 det.h 已经把
 * Det_ReportError 声明成 inline 空实现，本文件的定义会与它冲突，
 * 报出来的是"重复定义"这种指错方向的错误。这里给一条能直接定位的断言。 */
#if !defined(CONFIG_DET) || (CONFIG_DET == 0)
#error "det.c must not be compiled when CONFIG_DET is off"
#endif

/* 主机用例与"未跑 Kconfig 的独立编译"都不会有 autoconf.h 的这份定义。
 * 兜底值只为主机测试服务 —— 产品构建里由 Kconfig 生成，这里不参与。
 * 用 #ifndef 而不是无条件定义，避免与 autoconf.h 的值冲突（两份可编辑的同一个开关）。 */
#ifndef CONFIG_DET_MAX_RECORDS
#define CONFIG_DET_MAX_RECORDS 32
#endif

/** @brief 环容量（编译期常量，供索引与边界判断共用一份） */
#define DET_CAP ((uint32_t)CONFIG_DET_MAX_RECORDS)

/* 容量为 0 时下面的取槽位逻辑会写出界，且这种配置没有任何使用价值 ——
 * 在编译期拦掉，不要等到运行期踩内存。 */
_Static_assert(CONFIG_DET_MAX_RECORDS >= 1, "DET_MAX_RECORDS must be at least 1");

/** @brief 记录存储；静态零态即合法初态（见 det.h 的"为什么不提供 Init"） */
static Det_RecordType s_records[DET_CAP];

static uint32_t s_head;    /**< 下一个写入位置；等于 DET_CAP 时归零 */
static uint32_t s_used;    /**< 当前有效条数，上限 DET_CAP */
static uint32_t s_total;   /**< 累计上报次数（含已被覆盖） */
static uint32_t s_dropped; /**< 因环满被覆盖掉的条数 */
static uint32_t s_seq;     /**< 全局单调序号，Det_Clear 也不回退 */

void Det_ReportError(uint16_t module_id, uint8_t instance_id, uint8_t api_id,
                     uint16_t error_id)
{
    uint32_t now = hal_systick_ms();    /* 临界区外取时基，见文件头说明 */
    uint32_t slot;

    hal_irq_critical_enter();
    slot = s_head;
    s_seq++;
    s_records[slot].seq = s_seq;
    s_records[slot].at_ms = now;
    s_records[slot].module_id = module_id;
    s_records[slot].instance_id = instance_id;
    s_records[slot].api_id = api_id;
    s_records[slot].error_id = error_id;

    slot++;
    if (slot >= DET_CAP) {
        slot = 0U;
    }
    s_head = slot;
    if (s_used < DET_CAP) {
        s_used++;
    } else {
        s_dropped++;
    }
    s_total++;
    hal_irq_critical_exit();
}

bool Det_Get(uint32_t age, Det_RecordType *out)
{
    uint32_t idx;
    bool ok = false;

    if (out == NULL) {
        return false;
    }
    hal_irq_critical_enter();
    if (age < s_used) {
        /* 最新一条在 s_head 的前一格（s_head 为 0 时回绕到末尾） */
        idx = (s_head == 0U) ? (DET_CAP - 1U) : (s_head - 1U);
        /* 再往回退 age 格；age < s_used ≤ DET_CAP，故两种分支都不会下溢 */
        idx = (idx >= age) ? (idx - age) : (idx + DET_CAP - age);
        *out = s_records[idx];
        ok = true;
    }
    hal_irq_critical_exit();
    return ok;
}

void Det_Clear(void)
{
    hal_irq_critical_enter();
    s_head = 0U;
    s_used = 0U;
    s_total = 0U;
    s_dropped = 0U;
    /* s_seq 刻意不清：清除后若从 1 重新开始，日志里会出现两段相同序号的记录，
     * 而 seq 的全部价值就是"判断两条之间有没有被覆盖"。 */
    hal_irq_critical_exit();
}

uint32_t Det_Capacity(void)
{
    return DET_CAP;
}

uint32_t Det_Used(void)
{
    return s_used;
}

uint32_t Det_Total(void)
{
    return s_total;
}

uint32_t Det_Dropped(void)
{
    return s_dropped;
}
