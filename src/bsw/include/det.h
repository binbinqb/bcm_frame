/**
 * @file    det.h
 * @brief   开发期错误记录（Det）—— 有界 RAM 环形缓冲 + shell 出口
 *
 * @details Det 是**开发期黑匣子**，不是 Dem：它只负责"把错误按发生顺序记下来，
 *          让人能当场看见"，不做去抖、不判 DTC、不写非易失存储。
 *
 * @section DET_SCOPE 能力边界（越界即错）
 *
 *          | 做 | 不做 |
 *          |---|---|
 *          | 记录 `(模块, 实例, 接口, 错误码, 时刻)` | 不判断严重度、不去抖、不老化 |
 *          | 环形覆盖最旧，计 `dropped` | 不持久化（掉电即失，那是 NvM 的事） |
 *          | 任意上下文可调用（含 ISR） | 不转 DTC（那是 Dem 的事） |
 *          | 经 shell 查看 | 不经 UDS 暴露（排查底层问题时不该先要会话解锁） |
 *
 *          **"不转 DTC"是验收硬点**：调用本模块后 `19 02` 必须无变化。
 *          否则有人会把 Det 当 Dem 用，等到量产才发现 DTC 里混进了开发期噪声。
 *
 * @section DET_ISR 并发模型
 *
 *          写者：主循环与 ISR 都可能调用 @ref Det_ReportError。
 *          读者：shell 任务调用 @ref Det_Get / @ref Det_Statistics。
 *          同步：写指针与计数器的更新在 @ref hal_irq_critical_enter 内完成，
 *               临界区只包住"取槽位 + 写字段 + 推进指针"，**不含取时基**。
 *          @warning 临界区必须可嵌套 —— 调用方可能已在临界区内。
 *                   `hal_irq_critical_exit` 按深度恢复，不无条件开中断。
 *
 * @section DET_NO_INIT 为什么不提供 Det_Init
 *
 *          零状态（空环、seq=0）本身就是合法初态，静态对象已全部清零。
 *          多一个 Init 就多一个"忘了调它"的失败模式，而这类失败是静默的：
 *          记录能写进去、shell 却读不到，排查成本远高于收益。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-02 | binbina | 首版：环形记录 + 临界区保护 + 统计，无 Init |
 * | V1.1.0 | 2026-11-02 | binbina | `error_id` 加宽到 16 位（HAL 错误码到 -403，8 位会截断）；新增模块编号登记表；引入 autoconf.h 并给出 `CONFIG_DET=n` 时的 inline 空实现 |
 *
 * @ingroup bsw_diag
 */
#ifndef DET_H
#define DET_H

#include <stdbool.h>
#include <stdint.h>

/* **必须包含**：本文件的 Det_ReportError 声明按 CONFIG_DET 分支，若调用方看不到
 * 这个宏，就会走到"未定义 ⇒ 空实现"那一支，Det 从此静默不工作。
 * 这与 `uds_user.h` 曾经的缺陷同型：`CONFIG_UDS_*` 未生效导致台架直通从未起作用，
 * 且编译、门禁、镜像全绿 —— 没有任何一处会报错。 */
#include "autoconf.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 模块编号（Det 记录里的命名空间）
 *
 * @details **集中登记**，不允许各模块在自己文件里另编一套：模块编号是全局
 *          命名空间，两处定义必然冲突，而冲突后的表现是"日志里两个不同模块
 *          显示成同一个名字"，比没有日志更难查。
 * @note 取值从 1 起，0 保留为"未分类"。新增模块只追加，不改既有值（已出的
 *       日志要能对上）。
 */
typedef enum {
    DET_MOD_UNKNOWN = 0x00U, /**< 未分类（不应出现在正常路径） */
    DET_MOD_BOARD   = 0x01U, /**< 板级装配：board_init 的初始化步骤失败 */
    DET_MOD_IOHWAB  = 0x02U, /**< 本地 I/O：采样/输出的故障与恢复 */
    DET_MOD_CANIF   = 0x03U  /**< CanIf：发送失败首次出现 */
} Det_ModuleIdType;

/**
 * @brief 一条错误记录
 * @note 字段刻意保持可判读：`seq` 用来判断"相邻两条之间有没有被覆盖"，
 *       `at_ms` 用来把错误和台架时间线对上。两者都不参与任何决策。
 */
typedef struct {
    uint32_t seq;         /**< 全局单调序号，从 1 起；清除记录也不回退 */
    uint32_t at_ms;       /**< 记录时刻（@ref hal_systick_ms），单位 ms */
    uint16_t module_id;   /**< 模块编号，取自 @ref Det_ModuleIdType */
    uint16_t error_id;    /**< 错误码。**16 位**：HAL 模块段码到 -403，8 位会截断 */
    uint8_t  instance_id; /**< 实例号：I/O 用信号下标，CanIf 用 0 */
    uint8_t  api_id;      /**< 出错接口编号；0 表示"非接口级错误" */
} Det_RecordType;

/** @brief 错误码 0 的语义：**恢复**（该实例从故障态回到正常） */
#define DET_ERR_RECOVERED   (0U)

/**
 * @brief 记录一条错误
 *
 * @param[in] module_id   模块编号，取自 @ref Det_ModuleIdType
 * @param[in] instance_id 实例号：I/O 用信号下标，单实例模块填 0
 * @param[in] api_id      接口编号，非接口级错误填 0
 * @param[in] error_id    错误码（16 位）；传 @ref DET_ERR_RECOVERED 表示"已恢复"
 *
 * @note **任意上下文可调用**（主循环 / ISR）。不阻塞、不打印、不回调。
 * @note 环满时覆盖最旧一条，@ref Det_Dropped 加 1 —— 覆盖而不是丢弃新记录，
 *       因为"最近发生了什么"比"最早发生了什么"更有用。
 * @warning 只应记录**状态跳变**（正常→故障、故障→正常），不要在周期性路径里
 *          无条件调用：iohwab 每 10 ms 一次采样，逐次上报会让 32 条的环在两秒内
 *          被同一个错误刷满，日志反而失去价值。
 */
#if defined(CONFIG_DET) && (CONFIG_DET != 0)
void Det_ReportError(uint16_t module_id, uint8_t instance_id, uint8_t api_id,
                     uint16_t error_id);
#else
/**
 * @brief `CONFIG_DET` 关闭时的空实现
 *
 * @details 写成 inline 而不是"让调用方自己写 `#if`"，是为了让调用点保持干净，
 *          同时满足两条硬约束：
 *          - 关闭后镜像里**不出现** `Det_ReportError` 符号（inline 无外部链接）；
 *          - 调用方**不需要**知道自己依赖了 Det 的开关（否则每加一个调用点就要
 *            在业务代码里判断一次配置，漏判就是链接失败或静默不记录）。
 * @note 参数一律 `(void)` 掉，避免 `/W4` 的未使用形参告警。
 */
static inline void Det_ReportError(uint16_t module_id, uint8_t instance_id,
                                   uint8_t api_id, uint16_t error_id)
{
    (void)module_id;
    (void)instance_id;
    (void)api_id;
    (void)error_id;
}
#endif

/**
 * @brief 取一条记录（按"距最新多远"索引）
 *
 * @param[in]  age 0 = 最新一条，1 = 倒数第二条，依此类推
 * @param[out] out 输出记录，不得为 NULL
 *
 * @retval true  取到（`age < ` @ref Det_Used）
 * @retval false age 超出当前有效条数，或 out 为 NULL；此时不修改 out
 *
 * @note 读侧加临界区，保证拿到的是**同一条**记录的完整快照，
 *       不会出现"seq 是新的、at_ms 是旧的"这种撕裂。
 */
bool Det_Get(uint32_t age, Det_RecordType *out);

/** @brief 清空记录与统计；`seq` 继续递增，清除后不会出现序号重复 */
void Det_Clear(void);

/** @brief 环容量（= `CONFIG_DET_MAX_RECORDS`） */
uint32_t Det_Capacity(void);

/** @brief 当前有效条数（≤ @ref Det_Capacity） */
uint32_t Det_Used(void);

/** @brief 自上次 @ref Det_Clear 以来的累计上报次数（含已被覆盖的） */
uint32_t Det_Total(void);

/** @brief 因环满被覆盖掉的条数；`Dropped > 0` 说明记录不完整 */
uint32_t Det_Dropped(void);

#ifdef __cplusplus
}
#endif

#endif /* DET_H */
