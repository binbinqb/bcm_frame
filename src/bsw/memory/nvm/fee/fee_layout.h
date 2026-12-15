/**
 * @file    fee_layout.h
 * @brief   Fee 盘上块头布局版本契约。
 * @details 只描述固定宽度的 16 字节块头及其分类规则，可由 host 测试独立包含，
 *          不依赖 Fee 状态机与硬件地址宽度。
 */

#ifndef FEE_LAYOUT_H
#define FEE_LAYOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "fee_extra.h"
#include "nvm_layout.h"

/** @brief Fee 盘上块头格式。 */
typedef struct _Fee_BlockHeadInfoType_
{
    uint8_t startInfo[4];       /**< 块头起始标记。 */
    uint8_t blockNumber[2];     /**< 物理块号，小端。 */
    uint8_t reserved0[2];       /**< 保留字段。 */
    uint8_t phyAddr[4];         /**< 业务数据物理地址，小端。 */
    uint8_t layout_version;     /**< 持久化布局版本。 */
    uint8_t crc8;               /**< 前 13 字节 CRC8。 */
    uint8_t reserved1[2];       /**< 保留字段。 */
} Fee_BlockHeadInfoType;

/** @brief 块头固定长度。 */
#define FEE_BLOCK_HEAD_INFO_SIZE ((uint16_t)sizeof(Fee_BlockHeadInfoType))
/** @brief 当前格式 CRC 覆盖长度。 */
#define FEE_BLOCK_CALC_HEAD_INFO_CRC8_LEN (13U)
/** @brief 旧格式 CRC 覆盖长度。 */
#define FEE_BLOCK_LEGACY_CRC8_LEN (12U)
/** @brief 起始标记字段索引。 */
#define FEE_BLOCK_HEAD_INFO_START_INFO_IDX (0U)
/** @brief 块号字段索引。 */
#define FEE_BLOCK_HEAD_INFO_BLOCK_NUMBER_IDX (4U)
/** @brief 数据物理地址字段索引。 */
#define FEE_BLOCK_HEAD_INFO_PHY_ADDR_IDX (8U)
/** @brief 当前格式 CRC 字段索引。 */
#define FEE_BLOCK_HEAD_INFO_CRC8_IDX ((uint16_t)offsetof(Fee_BlockHeadInfoType, crc8))
/** @brief 布局版本字段索引。 */
#define FEE_BLOCK_HEAD_INFO_LAYOUT_VERSION_IDX \
    ((uint16_t)offsetof(Fee_BlockHeadInfoType, layout_version))
/** @brief 旧格式 CRC 字段索引。 */
#define FEE_BLOCK_LEGACY_CRC8_IDX (12U)
/** @brief 有效块头起始标记。 */
#define FEE_BLOCK_HEAD_INFO_START_INFO (0xAAAAAAAAUL)

/** @brief 盘上块头分类结果。 */
typedef enum
{
    FEE_BLOCK_HEADER_INVALID = 0x00, /**< 标记或 CRC 无效。 */
    FEE_BLOCK_HEADER_CURRENT = 0x01, /**< 与当前布局版本一致。 */
    FEE_BLOCK_HEADER_LAYOUT_MISMATCH = 0x02 /**< 可识别，但布局版本不一致。 */
} Fee_BlockHeaderStateType;

/**
 * @brief 识别块头格式。
 * @param[in] crc8Method CRC8 计算函数。
 * @param[in] data 16 字节块头。
 * @param[out] diskVersion 识别出的盘上版本；旧格式返回 0。
 * @return 块头分类结果。
 */
static inline Fee_BlockHeaderStateType Fee_BlockInspectHeadInfo(
    Fee_calcCrc8Type crc8Method,
    const uint8_t *data,
    uint8_t *diskVersion)
{
    uint32_t startInfo;
    uint8_t currentCrc;
    uint8_t legacyCrc;

    if((crc8Method == NULL) || (data == NULL) || (diskVersion == NULL))
    {
        return FEE_BLOCK_HEADER_INVALID;
    }

    (void)memcpy(&startInfo, &data[FEE_BLOCK_HEAD_INFO_START_INFO_IDX], sizeof(startInfo));
    if(startInfo != FEE_BLOCK_HEAD_INFO_START_INFO)
    {
        return FEE_BLOCK_HEADER_INVALID;
    }

    currentCrc = crc8Method((void *)data, FEE_BLOCK_CALC_HEAD_INFO_CRC8_LEN);
    if(currentCrc == data[FEE_BLOCK_HEAD_INFO_CRC8_IDX])
    {
        *diskVersion = data[FEE_BLOCK_HEAD_INFO_LAYOUT_VERSION_IDX];
        return (*diskVersion == (uint8_t)NVM_LAYOUT_VERSION) ?
            FEE_BLOCK_HEADER_CURRENT : FEE_BLOCK_HEADER_LAYOUT_MISMATCH;
    }

    legacyCrc = crc8Method((void *)data, FEE_BLOCK_LEGACY_CRC8_LEN);
    if(legacyCrc == data[FEE_BLOCK_LEGACY_CRC8_IDX])
    {
        *diskVersion = 0U;
        return FEE_BLOCK_HEADER_LAYOUT_MISMATCH;
    }

    return FEE_BLOCK_HEADER_INVALID;
}

/**
 * @brief 判断块头是否要求擦除旧布局。
 * @param[in] state 块头分类结果。
 * @return 布局不匹配返回 true，其余返回 false。
 */
static inline bool Fee_BlockNeedsLayoutErase(Fee_BlockHeaderStateType state)
{
    return (state == FEE_BLOCK_HEADER_LAYOUT_MISMATCH);
}

_Static_assert(sizeof(Fee_BlockHeadInfoType) == 16U, "Fee block header must remain 16 bytes");

#endif /* FEE_LAYOUT_H */
