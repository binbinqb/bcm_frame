/**
 * @file    boot_image.h
 * @brief   镜像校验：32 B 头（`app_hdr.h`）+ 全量 CRC，只回答"这个槽能不能跑"。
 *
 * @details 本模块**不做选择决策**（决策在 `boot_select`），也**不改任何 Flash**
 *          ——它把"看镜像"这件事与"做决定/记账"分开，决策逻辑才能在主机上穷举测试。
 *
 *          校验顺序（任何一步失败即返回 false，后续不再看）：
 *          @code
 *            1 魔数 / 头版本 / 头大小 / image_size 范围与对齐
 *            2 头 CRC（前 28 B）——先验"这份头可信"，否则长度字段本身就不可信
 *            3 安全计数 >= Meta 下限（防降级）
 *            4 全量 CRC（覆盖 [槽基址, +image_size)，两个 CRC 字段按 0）
 *          @endcode
 *
 * @warning 全量 CRC 会**读满整个有效镜像**（最大 480 KiB）。这是 Boot 快路径里
 *          唯一的耗时项（@120 MHz 下约 1~2 ms 量级，实测后回填）；调用点只在
 *          启动决策时执行一次，不进周期循环。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2 首版：头校验 + 全量 CRC + 安全计数下限|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOT_BOOT_IMAGE_H
#define BCM_BOOT_BOOT_IMAGE_H

#include <stdint.h>
#include <stdbool.h>

#include "app_hdr.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 单槽校验结果（`boot_select` 的输入视图由它填充）。 */
typedef struct
{
    bool hdr_valid;             /**< 头字段（魔数/版本/长度/头CRC/安全计数）全部通过。 */
    bool crc_valid;             /**< 全量 CRC 与头内 expected_image_crc32 一致。 */
    uint32_t image_size;        /**< 头声明的有效镜像长度（hdr_valid 时有效）。 */
    uint32_t image_crc;         /**< 头内声明的预期 CRC（hdr_valid 时有效）。 */
    uint32_t software_version;  /**< 头内软件版本（诊断/降级参考）。 */
    uint32_t security_counter;  /**< 头内安全计数（防降级）。 */
} boot_image_info_t;

/**
 * @brief  读取槽内镜像头指针（**不做校验**，调用方自行判空/判字段）。
 * @param[in] slot_base 槽基址（`BOOTIF_APP_A_BASE` / `BOOTIF_APP_B_BASE`）。
 * @return 指向 `slot_base + BOOTIF_APP_HEADER_OFF` 的只读指针。
 * @note   返回指针指向 PFlash 内存映射区，字段按目标端小端解释。
 */
const bootif_app_hdr_t *boot_image_hdr(uint32_t slot_base);

/**
 * @brief  校验一个槽的镜像。
 * @param[in]  slot_base    槽基址。
 * @param[in]  min_security Meta 的 `min_security_counter` 下限（0 = 不限制）。
 * @param[out] out          校验结果；可为 NULL（只问"能不能跑"）。
 * @return true 头有效**且**全量 CRC 通过（可运行）；false 否则。
 * @note   头有效但 CRC 失败时 `out->hdr_valid = true, out->crc_valid = false`
 *         ——决策层需要区分"根本没镜像"与"镜像坏了"。
 */
bool boot_image_check(uint32_t slot_base, uint32_t min_security, boot_image_info_t *out);

/**
 * @brief  按镜像头声明的长度重算整镜像 CRC（**不含**头有效性判断）。
 * @param[in] slot_base 槽基址；`image_size` 取自该槽的头。
 * @return 重算值（调用方与头内 `expected_image_crc32` 比对）。
 * @note   两个 CRC 字段按 0 参与计算——与后构建打包脚本的算法必须逐字节一致。
 */
uint32_t boot_image_crc(uint32_t slot_base, uint32_t image_size);

#ifdef __cplusplus
}
#endif

#endif /* BCM_BOOT_BOOT_IMAGE_H */
