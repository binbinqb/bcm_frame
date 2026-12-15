/**
 * @file    app_hdr.h
 * @brief   App 镜像头格式：魔数、兼容性、长度与双层 CRC。
 *
 * @details 镜像在 bank 内的固定布局（偏移相对各自 bank 起始，常量见 `boot_layout.h`）：
 * @code
 *   0x000000  1 KiB   向量表（IAR .intvec）
 *   0x000400   32 B   镜像头（本文件定义）
 *   0x000420    ...   代码与只读数据
 *   image_size 末尾   有效镜像结束（长度由头自描述）
 * @endcode
 *
 * @note    **为什么头是 32 B 且自带两把 CRC**（定案 §4.1）：
 *          - 镜像必须**脱离 Meta** 仍可完成格式、长度和完整性验证——Meta 只是
 *            可变生命周期的缓存，不是镜像的唯一说明书；
 *          - `header_crc32` 保护"这份内容该被怎么解释"（长度、兼容性声明、
 *            预期 CRC 本身），`expected_image_crc32` 保护"内容本身"；
 *          - 计算顺序无循环依赖：先把两个 CRC 字段按 0 对
 *            `[slot_base, slot_base + image_size)` 算出 `expected_image_crc32`
 *            写入，再对头前 28 B 算 `header_crc32` 写入。
 *
 * @warning 本头文件只定义**格式**，不做校验。校验逻辑在 Boot 侧镜像验证模块，
 *          且**只能由 Boot 执行选择决策**——App 侧不得据此自行判定"我该不该启动"。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|T21-1 首版：16 B 头，含 cal_format 区间与头 CRC|
 * |2.0.0|2026-11-03|binbina|按定案 §4.1 重构为 32 B 头：新增 header_size/software_version/security_counter/expected_image_crc32，预期 CRC 从 bank 末尾移入头内|
 *
 * @author  binbina
 * @version 2.0.0
 */

#ifndef BCM_BOOTIF_APP_HDR_H
#define BCM_BOOTIF_APP_HDR_H

#include <stdint.h>
#include <stddef.h>

#include "boot_layout.h"

/* ================================================================
 * 1 常量
 * ================================================================ */

/** @brief 镜像魔数。与设计稿 §3.3 一致，`0xAABBCCDD`。 */
#define BOOTIF_APP_MAGIC   (0xAABBCCDDU)

/** @brief 当前镜像头格式版本。任何字段含义变化都必须 +1，不得静默复用保留字节。 */
#define BOOTIF_APP_HDR_VERSION   (1U)

/** @brief 镜像头大小（B）。与 @ref bootif_app_hdr_t 尺寸互相钉死。 */
#define BOOTIF_APP_HDR_SIZE      (BOOTIF_APP_HEADER_SIZE)

/** @brief 头 CRC 的覆盖范围：前 28 B（header_crc32 之外的全部字段）。 */
#define BOOTIF_APP_HDR_CRC_SPAN  (28U)

/* ================================================================
 * 2 镜像头结构（32 B，自然对齐、无填充）
 * ================================================================ */

/**
 * @brief App 镜像头（32 B）。
 * @note  字段顺序刻意让 `header_version` / `header_size` 紧跟魔数：低版本 Boot
 *        读到不认识的 `header_version` 时可以在**读长度之前**就拒绝，不必假设
 *        后续字段存在。
 */
typedef struct
{
    uint32_t magic;                /**< @ref BOOTIF_APP_MAGIC。 */
    uint16_t header_version;       /**< 本结构版本，当前 @ref BOOTIF_APP_HDR_VERSION。 */
    uint16_t header_size;          /**< 固定为 32 B（@ref BOOTIF_APP_HDR_SIZE）。 */
    uint32_t image_size;           /**< 从槽基址开始的有效镜像长度（含向量表与本头）。 */
    uint32_t software_version;     /**< 可比较的软件版本（单调递增，由发布工具填）。 */
    uint16_t cal_format_min;       /**< 可接受的最低标定格式版本（含）。 */
    uint16_t cal_format_max;       /**< 可接受的最高标定格式版本（含）。 */
    uint32_t security_counter;     /**< 防降级计数；Demo 可为 0。 */
    uint32_t expected_image_crc32; /**< 预期 CRC32：覆盖 [槽基址, +image_size)，计算时本字段与 header_crc32 按 0。 */
    uint32_t header_crc32;         /**< 覆盖本结构前 28 B 的 CRC32（CRC-32/ISO-HDLC，同整镜像算法）。 */
} bootif_app_hdr_t;

/* 头的物理尺寸与布局常量必须互相钉死；任何一侧被改都必须在这里报错。
 * 少了这些，`BOOTIF_APP_CODE_OFF` 与结构体尺寸会各走各的，表现为
 * "代码从头的中间开始执行"或"两颗编译器算出两个 CRC"。 */
_Static_assert(sizeof(bootif_app_hdr_t) == BOOTIF_APP_HDR_SIZE, "app header size != 32 bytes");
_Static_assert(offsetof(bootif_app_hdr_t, image_size) == 8U, "image_size must be at offset 8");
_Static_assert(offsetof(bootif_app_hdr_t, expected_image_crc32) == 24U,
               "expected_image_crc32 must be at offset 24");
_Static_assert(offsetof(bootif_app_hdr_t, header_crc32) == 28U, "header_crc32 must be at offset 28");
_Static_assert(BOOTIF_APP_HDR_CRC_SPAN == 28U, "header crc span must be 28 bytes");

/* 头必须完整落在 bank 内，且代码起始不与向量表重叠（boot_layout.h 5.4 已验偏移，
 * 这里从结构体尺寸侧再确认一次，两处独立推导同一结论才算"没漂移"）。 */
_Static_assert((BOOTIF_APP_HEADER_OFF + sizeof(bootif_app_hdr_t)) == BOOTIF_APP_CODE_OFF,
               "app header does not end where code starts");

/* ================================================================
 * 3 整镜像 CRC 覆盖范围
 * ================================================================ */

/**
 * @brief 整镜像 CRC 的覆盖范围。
 * @details 从 bank 起始覆盖到**镜像头声明的有效长度**为止，即
 *          `[slot_base, slot_base + image_size)`。CRC 只保护有效内容，
 *          槽内有效长度之后的编程残留不影响校验——这是"同一槽可多次
 *          增量刷写且长度可变"的前提。
 *
 * @note    这也解释了后构建脚本为什么必须先把镜像内未覆盖区域填成固定值：
 *          CRC 会扫过整个有效长度，而 **PFlash 擦除态不保证能安全读出 `0xFF`**
 *          （带 ECC 的 PFlash 读未编程区域可能直接报 ECC 错）。详见后构建脚本。
 * @note    同一版本的 A/B 镜像因链接基址不同，CRC32 **必然不同**——校验只能用
 *          每个镜像自己的头字段，不能拿 A 的 CRC 去比对 B。
 */
#define BOOTIF_APP_IMAGE_CRC_SPAN(hdr)  ((hdr).image_size)

#endif /* BCM_BOOTIF_APP_HDR_H */
