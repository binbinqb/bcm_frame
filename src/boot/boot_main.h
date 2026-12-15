/**
 * @file    boot_main.h
 * @brief   Bootloader 入口：读请求字 → 决定跳转/驻留 → 不返回。
 * @details 装配与决策分离：本文件只做"顺序"，每个判断的规则在
 *          `boot_req` / `boot_image` / `boot_select` / `boot_jump` 里。
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2a 首版：请求字 + 启动决策 + 裸跳转 + 驻留循环|
 */

#ifndef BCM_BOOT_BOOT_MAIN_H
#define BCM_BOOT_BOOT_MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Bootloader 主流程（**不返回**：跳转 App / 驻留等刷写 / 停机）。
 * @return 仅为满足签名；实际路径都不会返回。
 * @note  由工程 `main.c` 在 `CONFIG_BOOTLOADER=y` 时调用。
 *        调用前不得有任何外设已初始化——快路径只允许碰时钟与 DFlash，
 *        这样才能裸跳转到 App（Boot 开过的外设都会变成 App 的隐患）。
 */
int Boot_Main(void);

#ifdef __cplusplus
}
#endif

#endif /* BCM_BOOT_BOOT_MAIN_H */
