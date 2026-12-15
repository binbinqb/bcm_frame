/**
 * @file    boot_image.c
 * @brief   镜像校验实现：头字段 + 双层 CRC（算法复用 `kernel/Common/crc32`）。
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2 首版|
 */

#include "boot_image.h"

#include "boot_layout.h"
#include "crc32.h"

/** @brief 头内两个 CRC 字段的长度（计算整镜像 CRC 时按 0 处理）。 */
#define BOOT_IMAGE_CRC_FIELDS_SIZE   (8U)

static const uint8_t s_zero_crc_fields[BOOT_IMAGE_CRC_FIELDS_SIZE] = {0U};

const bootif_app_hdr_t *boot_image_hdr(uint32_t slot_base)
{
    return (const bootif_app_hdr_t *)(uintptr_t)(slot_base + BOOTIF_APP_HEADER_OFF);
}

uint32_t boot_image_crc(uint32_t slot_base, uint32_t image_size)
{
    const bootif_app_hdr_t *hdr = boot_image_hdr(slot_base);
    uint32_t crc;

    /* [槽基址, 头) ：向量表 + 头之前的全部内容 */
    crc = crc32_update(crc32_init(), (const uint8_t *)(uintptr_t)slot_base,
                       BOOTIF_APP_HEADER_OFF);
    /* 头内前 24 B（到 expected_image_crc32 之前） */
    crc = crc32_update(crc, (const uint8_t *)hdr, 24U);
    /* 两个 CRC 字段按 0 */
    crc = crc32_update(crc, s_zero_crc_fields, BOOT_IMAGE_CRC_FIELDS_SIZE);
    /* 头之后到镜像末尾 */
    if (image_size > BOOTIF_APP_CODE_OFF)
    {
        crc = crc32_update(crc, (const uint8_t *)(uintptr_t)(slot_base + BOOTIF_APP_CODE_OFF),
                           image_size - BOOTIF_APP_CODE_OFF);
    }

    return crc32_final(crc);
}

bool boot_image_check(uint32_t slot_base, uint32_t min_security, boot_image_info_t *out)
{
    const bootif_app_hdr_t *hdr = boot_image_hdr(slot_base);
    uint32_t hdr_crc;

    if (out != NULL)
    {
        /* 先给"什么都没通过"的初值：任何提前返回的路径都不留下半截结果。 */
        out->hdr_valid = false;
        out->crc_valid = false;
        out->image_size = 0U;
        out->image_crc = 0U;
        out->software_version = 0U;
        out->security_counter = 0U;
    }

    if (hdr->magic != BOOTIF_APP_MAGIC)
    {
        return false;
    }
    if ((hdr->header_version != BOOTIF_APP_HDR_VERSION) ||
        (hdr->header_size != (uint16_t)BOOTIF_APP_HDR_SIZE))
    {
        return false;
    }
    /* 长度必须装得下"向量表 + 32 B 头"，且不越出槽；同时按 phrase 对齐——
     * 未对齐的长度意味着打包脚本与这里对"有效镜像"的理解已经不一致。 */
    if ((hdr->image_size < BOOTIF_APP_CODE_OFF) ||
        (hdr->image_size > BOOTIF_APP_SIZE) ||
        ((hdr->image_size % BOOTIF_PHRASE_SIZE) != 0U))
    {
        return false;
    }

    /* 头 CRC 先算：长度字段本身要被它保护，否则"改长度"就能绕过整镜像校验。 */
    hdr_crc = crc32_calc((const uint8_t *)hdr, BOOTIF_APP_HDR_CRC_SPAN);
    if (hdr_crc != hdr->header_crc32)
    {
        return false;
    }

    /* 安全计数：低于 Meta 下限 = 降级，直接拒绝。 */
    if (hdr->security_counter < min_security)
    {
        return false;
    }

    if (out != NULL)
    {
        out->hdr_valid = true;
        out->image_size = hdr->image_size;
        out->image_crc = hdr->expected_image_crc32;
        out->software_version = hdr->software_version;
        out->security_counter = hdr->security_counter;
        out->crc_valid = (boot_image_crc(slot_base, hdr->image_size) ==
                          hdr->expected_image_crc32);
        return out->crc_valid;
    }

    return boot_image_crc(slot_base, hdr->image_size) == hdr->expected_image_crc32;
}
