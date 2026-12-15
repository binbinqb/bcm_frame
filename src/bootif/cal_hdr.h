/**
 * @file    cal_hdr.h
 * @brief   公共标定区数据包格式：头部、校验与单槽上限。
 *
 * @details 标定槽**不是 C 结构体的直接内存镜像**，而是带固定字节序、明确长度的
 *          独立数据包。原因很实际：标定数据由 PC 端工具生成、经 UDS 下载，
 *          它的布局不能随编译器对齐规则或结构体字段调整而变——否则
 *          "同一份标定刷进不同编译器的固件就读不出来"。
 *
 * @par 槽内布局（偏移相对槽起始，槽本身 32 KiB、2 KiB 对齐）
 * @code
 *   0x0000   32 B   包头（本文件定义）
 *   0x0020    ...   payload（≤ 32736 B）
 * @endcode
 * 包头 32 B 同时满足 **8 B phrase 对齐**，因此 payload 起始天然对齐，
 * 下载时不需要在 Boot 侧做跨 phrase 拼接。
 *
 * @note    **与 App 的兼容性是整体**：App 镜像头携带 `cal_format_min/max`，
 *          Boot 只选择格式落在该区间内的标定槽。所以**改包头格式 = 改兼容性**，
 *          `format_version` 必须 +1，不得只在末尾追加字段就当作兼容。
 *
 * @warning 本文件只定义格式与上限，**不做校验**。校验顺序（长度 → 产品/硬件变体 →
 *          CRC）由 `CalIf` 实现，且**必须先验头 CRC 再信 header 里的任何一个长度字段**——
 *          否则一个被踩坏的 `payload_length` 会让校验器去读越界的区域。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|T21-1 首版：32 B 包头，payload 8 B 对齐|
 * |1.1.0|2026-11-03|binbina|按定案 §2.3 移除 PFlash 槽尺寸依赖，payload 上限改由 CalStore 合同冻结后定义|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOTIF_CAL_HDR_H
#define BCM_BOOTIF_CAL_HDR_H

#include <stdint.h>
#include <stddef.h>

#include "boot_layout.h"   /* 仅复用 BOOTIF_PHRASE_SIZE 对齐检查；槽尺寸不再来自 PFlash */

/* ================================================================
 * 1 常量
 * ================================================================ */

/** @brief 标定包魔数。与 App 镜像魔数刻意不同，避免"把 App 当标定读"。 */
#define BOOTIF_CAL_MAGIC   (0x43414C31U)   /**< "CAL1" 的 ASCII。 */

/** @brief 包头格式版本。字段含义变化必须 +1。 */
#define BOOTIF_CAL_FMT_VERSION   (1U)

/* ⚠ 定案 §2.3 已把标定区从 PFlash 挪到 DFlash `0x09000` 起的 90 KiB 预留区，
 * `BOOTIF_CAL_SLOT_SIZE` 不复存在。**CalStore 的容量、冗余份数、掉电提交、
 * 擦写寿命与 App/标定格式兼容合同尚未冻结**（定案 §2.3 末段），在冻结之前
 * 本头文件不得定义任何"槽大小/payload 上限"常量——把"预留地址"当
 * "已由 NvM 管理"正是定案点名要防的错误。
 */

/* ================================================================
 * 2 包头结构
 * ================================================================ */

/**
 * @brief 标定包头（32 B，自然对齐、无填充）。
 * @note  字段顺序刻意把两个 2 B 字段排在 `format_version` 之后、4 B 字段之前，
 *        这样整结构无填充；若把 `hw_variant` 挪到 4 B 字段之间，编译器会插 2 B
 *        空洞，跨编译器就不一致了。
 * @note  `hdr_crc32` 放在**最后**：校验方必须先按固定偏移 28 取出它，
 *        再回算前 28 B。若把它放中间，"算 CRC 时要不要跳过自己"就成了歧义。
 */
typedef struct
{
    uint32_t magic;            /**< @ref BOOTIF_CAL_MAGIC。 */
    uint16_t format_version;   /**< 包头格式版本，当前 @ref BOOTIF_CAL_FMT_VERSION。 */
    uint16_t hardware_variant; /**< 硬件变体（不同板型的标定不可混用）。 */
    uint32_t dataset_version;  /**< 数据版本号，单调递增，用于选新与降级判断。 */
    uint32_t product_id;       /**< 产品标识（与 App 的产品身份匹配）。 */
    uint32_t payload_length;   /**< payload 字节数；上限待 CalStore 合同冻结后定义。 */
    uint32_t sequence;         /**< 同一 dataset_version 内的写入序号，用于双槽选新。 */
    uint32_t payload_crc32;    /**< 覆盖 payload 前 `payload_length` 字节。 */
    uint32_t hdr_crc32;        /**< 覆盖本头前 28 B。 */
} bootif_cal_hdr_t;

/* 尺寸与偏移必须锁死：跨编译器/跨版本不一致的直接后果是"Boot 读出的
 * payload_length 与生成器写入的不是同一偏移"，而这类错误不会报错，只会算出错 CRC。 */
_Static_assert(sizeof(bootif_cal_hdr_t) == 32U, "cal header size != 32 bytes");
_Static_assert(offsetof(bootif_cal_hdr_t, hdr_crc32) == 28U, "hdr_crc32 must be at offset 28");
_Static_assert((sizeof(bootif_cal_hdr_t) % BOOTIF_PHRASE_SIZE) == 0U,
               "cal header must be phrase aligned (8 B) so payload starts aligned");

/* 槽尺寸相关断言随 PFlash 标定区一并移除；CalStore 合同冻结后在
 * 本文件恢复"头 + payload 上限 = 槽大小"的同型约束。 */

/* ================================================================
 * 3 生成器侧的硬约束
 * ================================================================ */

/**
 * @brief 标定包生成器的自检宏。
 * @details 设计稿要求"标定包生成器必须拒绝超过单槽上限的产物，
 *          不得只靠后处理脚本截断超出内容"。生成器应把本断言放在自己的
 *          payload 结构体旁边，让"标定项加多了"在编译期就失败。
 * @param[in] max_bytes CalStore 合同冻结后由其定义传入的单槽 payload 上限。
 * @param[in] payload_bytes 生成器算出的 payload 实际字节数（编译期常量）。
 */
#define BOOTIF_CAL_ASSERT_FITS(max_bytes, payload_bytes)                       \
    _Static_assert((payload_bytes) <= (max_bytes),                             \
                   "calibration payload exceeds one cal slot; "                \
                   "split dataset or raise the CalStore slot size")

#endif /* BCM_BOOTIF_CAL_HDR_H */
