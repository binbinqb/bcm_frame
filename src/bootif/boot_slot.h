/**
 * @file    boot_slot.h
 * @brief   当前运行镜像所在的槽（A/B）判定
 * @details App 与 Boot 都要回答"我在哪个槽跑"：
 *          - App：写 F1F0 槽信息 DID、决定该确认哪一份 Meta 记录；
 *          - Boot：定位镜像头、决定下载目标槽。
 *
 *          判据用 **VTOR**——启动代码已按链接地址（`__VECTOR_TABLE`）设好，
 *          比任何"传参/编译宏"都可靠：不会有人忘记传，也不会出现
 *          "同一个二进制被刷进另一个槽"这种自相矛盾（那种情况下 VTOR 说真话，
 *          编译宏说假话）。
 *
 * @note    本模块是全项目**唯一**允许读 `SCB->VTOR` 的地方。
 *          `src/bsw` 下的代码属协议/服务层，出现 `drivers/cpu/cva/CVM014x.h`
 *          会被 `test_arch_layers` 判分层违规（实测抓过一次）。
 *
 * @warning 注释里不要写 `斜杠 + 星号` 的路径通配（如 `.../星号星号`）：
 *          C 注释不支持嵌套，IAR 会报 Pe009 "nested comment is not allowed"。
 *
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者   | 说明 |
 * |-------|------------|--------|------|
 * |1.0.0  |2026-11-04  |binbina|首版：收敛 boot_confirm 与 uds_tp_cantp 里三处重复的 VTOR 反推|
 */
#ifndef BCM_BOOTIF_BOOT_SLOT_H
#define BCM_BOOTIF_BOOT_SLOT_H

#include <stdint.h>

/** @brief 槽编号：A（`0x10000`，出厂默认）。 */
#define BOOT_SLOT_A   (0U)
/** @brief 槽编号：B（`0x88000`）。 */
#define BOOT_SLOT_B   (1U)

/**
 * @brief  当前运行镜像所在的槽
 * @return @ref BOOT_SLOT_A 或 @ref BOOT_SLOT_B
 *
 * @note   依赖 VTOR 已由启动代码设置。**Boot 在跳转前不要调它**——那时跑的是
 *         Boot 自己（VTOR 指向 `0x0`），返回 A 只代表"Boot 在低地址"，
 *         与"哪个 App 槽有效"无关。
 */
uint8_t BootSlot_Current(void);

/**
 * @brief  当前槽的基址
 * @return `BOOTIF_APP_A_BASE` 或 `BOOTIF_APP_B_BASE`
 *
 * @note   只用于打印/上报；判断"是哪个槽"请用 @ref BootSlot_Current，
 *         别拿地址做减法（布局常量改动后会静默错）。
 */
uint32_t BootSlot_Base(void);

#endif /* BCM_BOOTIF_BOOT_SLOT_H */
