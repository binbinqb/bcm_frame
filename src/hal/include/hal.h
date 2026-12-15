/**
 * @file hal.h
 * @brief 按 EarlyInit、Init、装配、Start 顺序调用，详见 hal/readme.md。
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次注入 #include "autoconf.h"：修复「宏不可见导致 条件编译静默删代码」（WDG 每 1 s 复位的根因） |
 * | V2.0.0 | 2026-12-15 | binbina | 明确启动时基错误和分阶段诊断语义 |
 * @ingroup  hal
 * | V2.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_H
#define HAL_H

#include <stdint.h>
#include "hal_comm.h"   /* hal_status_t / hal_err_t —— HAL 公共契约（含 hal_types.h） */

#include "autoconf.h"

/** @brief 启动报告阶段 */
typedef enum {
    HAL_BOOT_STAGE_HAL      = 0,  /**< HAL 段：复位原因 / CMU / 时基自检 / 看门狗逐路 */
    HAL_BOOT_STAGE_ASSEMBLY = 1   /**< 装配段收尾：sniffer 挂接 + shell 上电横幅 */
} hal_boot_stage_t;

/** @brief 降级位：可降级子系统启动失败的位掩码（`hal_boot_info_t::degraded`） */
#define HAL_BOOT_DEGRADED_I2C   (1U << 0)   /**< @ref hal_i2c_start 未完全成功 */
#define HAL_BOOT_DEGRADED_SPI   (1U << 1)   /**< @ref hal_spi_start 未完全成功 */
#define HAL_BOOT_DEGRADED_UART  (1U << 2)   /**< @ref hal_uart_start 未完全成功 */
#define HAL_BOOT_DEGRADED_PWM   (1U << 3)   /**< @ref hal_pwm_init  未完全成功 */

/**
 * @brief HAL 启动自检结果（只读快照，由 @ref Hal_Init / @ref Hal_Start 填写）
 * @note 供 启动报告 与需要"按子系统降级"的调用方消费；HAL 内部逻辑不依赖它。
 */
typedef struct {
    uint32_t core_clk_hz;   /**< 核心时钟频率（Hz），@ref Hal_Init 测得 */
    uint8_t  cmu_ok;        /**< @ref hal_cmu_init 结果：1=OK / 0=FAIL */
    uint8_t  systick_ok;    /**< @ref hal_systick_init 结果：1=OK / 0=FAIL */
    uint8_t  tick_ok;       /**< 时基自检：0=FAIL / 1=OK / 2=不适用(RTOS) */
    uint8_t  wdg_rc;        /**< @ref hal_wdg_start 返回码（hal_status_t 值） */
    uint8_t  i2c_rc;        /**< @ref hal_i2c_start 返回码（0=OK） */
    uint8_t  spi_rc;        /**< @ref hal_spi_start 返回码（0=OK） */
    uint8_t  uart_rc;       /**< @ref hal_uart_start 返回码（0=OK） */
    uint8_t  pwm_rc;        /**< @ref hal_pwm_init  返回码（0=OK） */
    uint8_t  degraded;      /**< 降级位掩码，见 HAL_BOOT_DEGRADED_* */
    uint32_t tick_t0;       /**< 时基自检起始 ms（仅裸机构建有意义） */
    uint32_t tick_t1;       /**< 时基自检结束 ms（仅裸机构建有意义） */
} hal_boot_info_t;

/**
 * @brief HAL 层"最早一步"—— 锁存复位原因
 * @details 必须早于时钟初始化调用（@ref hal_reset_init 的 @pre）。 失败无恢复路径（诊断不可用）⇒ 直接停车，与引入前行为一致。
 * @retval HAL_OK 锁存完成
 */
hal_status_t Hal_EarlyInit(void);

/**
 * @brief 基础外设初始化编排（含时钟，是 HAL 初始化的第一步）
 * @pre @ref Hal_EarlyInit 已完成（复位原因必须早于时钟）
 * @retval HAL_OK 致命项全部完成（致命项失败会直接停车，不返回）
 */
hal_status_t Hal_Init(void);

/**
 * @brief 启动监控与时基（装配之后调用）
 * @retval HAL_OK 时基正常，CMU 和 WDG 结果另查 Hal_BootInfo。
 * @retval HAL_ERR_HARDWARE 时基配置或裸机自检失败，已执行报告钩子。
 * @retval HAL_ERR_NOT_INIT 尚未执行 @ref Hal_Init（无可信时钟 ⇒ 拒绝配置时基）
 * @pre ① @ref Hal_Init 已完成 ② 装配段（Fee/Nvm 配置、shell 端口绑定）已完成 —— 看门狗启动即需喂狗
 */
hal_status_t Hal_Start(void);

/**
 * @brief 取 HAL 启动自检结果（只读）
 * @return 指向内部静态快照的指针（永不为 NULL；随各启动阶段更新）
 */
const hal_boot_info_t *Hal_BootInfo(void);

/**
 * @brief 启动报告挂点（弱符号，默认空实现）
 * @param [in] stage 当前阶段（见 @ref hal_boot_stage_t）
 * @note 由 HAL 内部在阶段末尾调用；debug 切面用同名强符号覆盖即可接管输出。 切面被切除时回落到空实现 ⇒ 整个 debug 切面可零成本切除。
 * @warning 调用点在 `Hal_Start` 的应用上下文（非 ISR）；覆盖实现不得阻塞过久。
 */
void hal_boot_report_hook(hal_boot_stage_t stage);

/**
 * @brief 切面周期推进挂点（弱符号，默认空实现）
 * @warning 调用点在任务 / 主循环上下文（非 ISR）；覆盖实现不得阻塞。
 */
void hal_aspect_task_hook(void);

/**
 * @}
 */

#endif /* HAL_H */
