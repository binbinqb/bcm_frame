/**
 * @file    boot_req.h
 * @brief   软件复位请求字：App → Boot 交接的唯一通道（16 B @ SRAM_U 最顶）。
 *
 * @details 布局与地址由 `boot_layout.h` 的 `BOOTIF_RAM_FLAG_*` 定义，三套 ICF
 *          都把该 16 B 划成 no-init 区（`__RAM_END` 收到 0x2000EFEF），
 *          SDK 启动文件的 ECC 初始化循环因此不会碰它。
 *
 *          @section BOOT_REQ_ECC 为什么读写顺序不能随便改
 *          请求字区**不在启动 ECC 初始化范围内**，意味着"从未写过的行"读出来会
 *          触发 ECC 错误（不可纠正 ⇒ HardFault）。而"是否写过"无法在运行时判定，
 *          所以约定一条**全路径成立**的规则：
 *
 *          @code
 *          App  / Boot 进入 main 的第一个动作 : boot_req_init()   写 0（建立 ECC）
 *          App 请求进 Boot                    : boot_req_arm()    写魔数
 *          Boot 读取（仅软件复位）            : boot_req_take()   先读后清零
 *          @endcode
 *
 *          只要"每个进过 main 的固件都写过 0"，软件复位后 Boot 读请求字就是安全的
 *          ——上一轮已经把那 16 B 的 ECC 初始化过了。反过来，**冷启动/看门狗/
 *          钉刷复位一律不读**（`boot_req_take(false)`），只写 0 建 ECC。
 *
 * @note    `boot_req_arm()` 之后立即调用 `hal_reset_system()`：屏障由 CMSIS 的
 *          `NVIC_SystemReset()` 内部 `__DSB()` 保证，本模块不再重复插屏障
 *          （多一层屏障不会更安全，只会让人以为"少了它就丢"）。
 *
 * @warning 本模块操作**绝对地址**，只能上板运行；主机测试不覆盖（见 P1b 台架
 *          `scripts/bench/boot_req_probe.py` 的实测证据）。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|T21-2 修订后首版：0x2000EFF0 请求字，读侧受复位原因门控|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOTIF_BOOT_REQ_H
#define BCM_BOOTIF_BOOT_REQ_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 请求类型（word0 魔数命中即为"请求进 Boot 编程会话"）。 */
typedef enum
{
    BOOT_REQ_NONE        = 0, /**< 无请求：按正常启动决策走。 */
    BOOT_REQ_PROGRAMMING = 1  /**< 请求进入 Boot 驻留（刷写）。 */
} boot_req_kind_t;

/**
 * @brief 把请求字区清零（同时完成该地址的 ECC 初始化）。
 * @note  App / Boot 进入 `main` 的第一个动作就调它——这是 `boot_req_take()`
 *        能安全读的前提，见文件头 @ref BOOT_REQ_ECC。
 * @note  调用者必须保证"每次运行至少调用一次"，否则下一轮软件复位后
 *        Boot 读请求字可能命中未初始化行（ECC 错误）。
 */
void boot_req_init(void);

/**
 * @brief 发布"请求进 Boot"（App 侧，必须在软件复位之前调用）。
 * @note  写完再调 `hal_reset_system()`；中间不要插入长耗时动作。
 */
void boot_req_arm(void);

/**
 * @brief Boot 侧取走请求（**先读后清零**，一次性）。
 * @param[in] software_reset 本次复位是否为软件复位（`HAL_RESET_CAUSE_SYS`）。
 * @return @ref BOOT_REQ_PROGRAMMING 表示 App 请求进 Boot；否则 @ref BOOT_REQ_NONE。
 * @note  `software_reset == false` 时**不读**，只写 0 建立 ECC——冷启动/钉刷/
 *        看门狗复位下 SRAM 内容不可信，读它既无意义又可能触发 ECC 错误。
 */
boot_req_kind_t boot_req_take(bool software_reset);

#ifdef __cplusplus
}
#endif

#endif /* BCM_BOOTIF_BOOT_REQ_H */
