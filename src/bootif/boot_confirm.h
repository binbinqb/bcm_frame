/**
 * @file    boot_confirm.h
 * @brief   App 侧"试运行确认"：把正在跑的 PENDING 槽转成 CONFIRMED。
 *
 * @details 定案 §5.3 的确认门槛分两路，本模块实现**自动那一路**：
 * @code
 *   App 启动 → 读 Meta → 若本槽是 PENDING ⇒ 开始计时
 *   连续健康运行 CONFIRM_DELAY_MS（默认 5 s）⇒ 写 CONFIRMED + 清 attempts
 *   期间任何复位 ⇒ 下次 Boot 的 attempts 记账会再消耗一次预算
 * @endcode
 *
 *          **为什么门槛不是"起来就确认"**：PENDING 的语义是"还没证明自己能活"。
 *          立刻确认等于把试运行预算作废——新镜像若在初始化后半段才崩（典型：
 *          外设/业务起来之后），永远回退不了。5 s 覆盖了 board_init + 首轮任务
 *          推进，且远小于"人发现异常"的时间。
 *
 * @note    健康判据当前取"时基在走 + 本函数被周期调用"（调用点就是周期任务表，
 *          能走到这里说明装配完成、主循环没卡死）。等 CAN/输出回读的判据落地后
 *          在本模块内追加，不需要改调用方。
 * @warning 本模块只允许在 **App** 工程编译（Boot 不确认自己）。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|首版：5 s 自动确认（对应 31 FF02 的手动路径另见 uds_service31）|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOTIF_BOOT_CONFIRM_H
#define BCM_BOOTIF_BOOT_CONFIRM_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 自动确认延迟（ms）：健康运行满这么久才把 PENDING 转 CONFIRMED。 */
#ifndef BOOT_CONFIRM_DELAY_MS
#define BOOT_CONFIRM_DELAY_MS   (5000U)
#endif

/**
 * @brief  初始化：读 Meta，判断本槽是否需要确认；需要则开始计时。
 * @note   在板级装配完成后调用（`hal_dflash` 必须已初始化）。
 */
void BootConfirm_Init(void);

/** @brief 周期推进（10 ms~100 ms 一次均可）；未到时间或不需要确认时立即返回。 */
void BootConfirm_Poll(void);

/** @brief 是否仍在等待确认（供诊断/日志用）。 */
bool BootConfirm_Pending(void);

/**
 * @brief  立即确认（测试仪 `31 01 FF02` 的实体）。
 * @return true = 本槽原为 PENDING 且已成功写 CONFIRMED；false = 不需要/写失败。
 * @note   与自动确认共用同一段落盘逻辑；手动路径只是不等 5 s。
 */
bool BootConfirm_Force(void);

#ifdef __cplusplus
}
#endif

#endif /* BCM_BOOTIF_BOOT_CONFIRM_H */
