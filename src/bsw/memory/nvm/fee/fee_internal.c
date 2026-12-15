/**
 * @file    fee_internal.c
 * @brief   Fee 硬件方法层 —— Fee_MethodType 5 个函数指针的 CVM014x 实现
 *
 * @details 移植自 nvm_demo/src/fee_internal.c: 原版直接持有 SDK FlashDrv
 *          (mcu.flashDrv), 本版改为全部走 hal_dflash 接口, 使 fee/nvm
 *          中间件与 SDK 彻底解耦(分层: fee -> fee_internal -> hal_dflash -> SDK)。
 *
 *          与 demo 的行为对应关系:
 *          | demo(SDK 直摸)                    | 本版(hal_dflash)                    |
 *          |-----------------------------------|-------------------------------------|
 *          | FlashDrv_Read1sSection(判空)      | hal_dflash_verify_blank             |
 *          | ProgramPhrase+CheckPhrase(逐8B)   | hal_dflash_program(内部三步)        |
 *          | CheckEccState+memcpy(读)          | hal_dflash_read(内部 ECC 检查)      |
 *          | EraseSector+判空+回读             | hal_dflash_erase(内部判空跳擦)      |
 *          | CRC8 查表                         | 保留原实现(纯计算)                  |
 *
 * @note    前提: hal_dflash_init 已成功执行(内部关 flash cache, 用 fee 的前提)。
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stddef.h>
#include "fee_extra.h"
#include "fee_internal.h"
#include "hal_dflash.h"

/*******************************************************************************
 * the defines
 ******************************************************************************/

/** @brief CRC8 查表长度(多项式 0x1D 全表) */
#define FEE_INTERNAL_CRC_TABLE_SIZE  (256U)

/*******************************************************************************
 * the typedefs
 ******************************************************************************/

/**
 * @brief fee 内部错误码(诊断用, 上层不感知)
 *
 * @details demo 同名机制保留: 出错时记录最后一次失败的环节,
 *          便于调试器观察 Fee_InternalErrors 定位问题。
 */
typedef enum
{
    FEE_INTERNAL_ERROR_WRITE_PHASE_UNEARSE = 0x00,  /**< 写入时目标 phrase 未擦除 */
    FEE_INTERNAL_ERROR_WRITE_PHASE_ERROR,           /**< 编程指令执行失败 */
    FEE_INTERNAL_ERROR_WRITE_PHASE_READBACK_ERROR,  /**< 写入后回读不一致 */
    FEE_INTERNAL_ERROR_READ_ERROR,                  /**< 读取时 ECC 失效 */
    FEE_INTERNAL_ERROR_READ_UNWRITE_ERROR,          /**< 读取目标从未写过(全空) */
    FEE_INTERNAL_ERROR_READ_READBACK_ERROR,         /**< 读取回读不一致 */
    FEE_INTERNAL_ERROR_UNKNOW = 0xFF,               /**< 未知/初始态 */
} Fee_InternalErrorsType;

/*******************************************************************************
 * the globals
 ******************************************************************************/

/** @brief CRC8 查表(多项式 0x1D, 初值/终值 0xFF, 与 demo 逐字节一致) */
static const uint8_t Fee_CrcTable8[FEE_INTERNAL_CRC_TABLE_SIZE] =
{
  0x00U, 0x1DU, 0x3AU, 0x27U, 0x74U, 0x69U, 0x4EU, 0x53U, 0xE8U, 0xF5U, 0xD2U,
  0xCFU, 0x9CU, 0x81U, 0xA6U, 0xBBU,
#if (FEE_INTERNAL_CRC_TABLE_SIZE == 256U)
  0xCDU, 0xD0U, 0xF7U, 0xEAU, 0xB9U, 0xA4U, 0x83U, 0x9EU, 0x25U, 0x38U, 0x1FU,
  0x02U, 0x51U, 0x4CU, 0x6BU, 0x76U, 0x87U, 0x9AU, 0xBDU, 0xA0U, 0xF3U, 0xEEU,
  0xC9U, 0xD4U, 0x6FU, 0x72U, 0x55U, 0x48U, 0x1BU, 0x06U, 0x21U, 0x3CU, 0x4AU,
  0x57U, 0x70U, 0x6DU, 0x3EU, 0x23U, 0x04U, 0x19U, 0xA2U, 0xBFU, 0x98U, 0x85U,
  0xD6U, 0xCBU, 0xECU, 0xF1U, 0x13U, 0x0EU, 0x29U, 0x34U, 0x67U, 0x7AU, 0x5DU,
  0x40U, 0xFBU, 0xE6U, 0xC1U, 0xDCU, 0x8FU, 0x92U, 0xB5U, 0xA8U, 0xDEU, 0xC3U,
  0xE4U, 0xF9U, 0xAAU, 0xB7U, 0x90U, 0x8DU, 0x36U, 0x2BU, 0x0CU, 0x11U, 0x42U,
  0x5FU, 0x78U, 0x65U, 0x94U, 0x89U, 0xAEU, 0xB3U, 0xE0U, 0xFDU, 0xDAU, 0xC7U,
  0x7CU, 0x61U, 0x46U, 0x5BU, 0x08U, 0x15U, 0x32U, 0x2FU, 0x59U, 0x44U, 0x63U,
  0x7EU, 0x2DU, 0x30U, 0x17U, 0x0AU, 0xB1U, 0xACU, 0x8BU, 0x96U, 0xC5U, 0xD8U,
  0xFFU, 0xE2U, 0x26U, 0x3BU, 0x1CU, 0x01U, 0x52U, 0x4FU, 0x68U, 0x75U, 0xCEU,
  0xD3U, 0xF4U, 0xE9U, 0xBAU, 0xA7U, 0x80U, 0x9DU, 0xEBU, 0xF6U, 0xD1U, 0xCCU,
  0x9FU, 0x82U, 0xA5U, 0xB8U, 0x03U, 0x1EU, 0x39U, 0x24U, 0x77U, 0x6AU, 0x4DU,
  0x50U, 0xA1U, 0xBCU, 0x9BU, 0x86U, 0xD5U, 0xC8U, 0xEFU, 0xF2U, 0x49U, 0x54U,
  0x73U, 0x6EU, 0x3DU, 0x20U, 0x07U, 0x1AU, 0x6CU, 0x71U, 0x56U, 0x4BU, 0x18U,
  0x05U, 0x22U, 0x3FU, 0x84U, 0x99U, 0xBEU, 0xA3U, 0xF0U, 0xEDU, 0xCAU, 0xD7U,
  0x35U, 0x28U, 0x0FU, 0x12U, 0x41U, 0x5CU, 0x7BU, 0x66U, 0xDDU, 0xC0U, 0xE7U,
  0xFAU, 0xA9U, 0xB4U, 0x93U, 0x8EU, 0xF8U, 0xE5U, 0xC2U, 0xDFU, 0x8CU, 0x91U,
  0xB6U, 0xABU, 0x10U, 0x0DU, 0x2AU, 0x37U, 0x64U, 0x79U, 0x5EU, 0x43U, 0xB2U,
  0xAFU, 0x88U, 0x95U, 0xC6U, 0xDBU, 0xFCU, 0xE1U, 0x5AU, 0x47U, 0x60U, 0x7DU,
  0x2EU, 0x33U, 0x14U, 0x09U, 0x7FU, 0x62U, 0x45U, 0x58U, 0x0BU, 0x16U, 0x31U,
  0x2CU, 0x97U, 0x8AU, 0xADU, 0xB0U, 0xE3U, 0xFEU, 0xD9U, 0xC4U
#endif
};

/** @brief 最近一次内部错误(诊断用, 调试器直接观察) */
Fee_InternalErrorsType Fee_InternalErrors = FEE_INTERNAL_ERROR_UNKNOW;

/*******************************************************************************
 * the functions
 ******************************************************************************/

/**
 * @brief 判断区域是否可写(全 0xFF)
 *
 * @param[in] sAddr 目标起始地址(DFlash 映射地址, 8 对齐)
 * @param[in] size  长度(字节, 8 的倍数)
 *
 * @return FLS_STATE_OK            全空, 可写
 * @return FLS_STATE_NOT_WRITABLE  不空(已写过)或判定操作本身失败
 */
Fls_StateType Fee_InternalIsWriteable(Fee_AddressType sAddr, uint32_t size)
{
    Fls_StateType ret = FLS_STATE_NOT_WRITABLE;
    bool          blank = false;

    if ((hal_dflash_verify_blank((uint32_t)sAddr, size, &blank) == HAL_OK) && blank)
    {
        ret = FLS_STATE_OK;
    }
    return ret;
}

/**
 * @brief 写入数据(逐 8B phrase: 判空 -> 编程 -> 回读, 三步由 hal_dflash_program 内聚)
 *
 * @details hal_dflash_program 内部逐 phrase 执行与 demo 完全一致的三步时序,
 *          本层只做错误码翻译。size 须为 8 的倍数(fee 侧已按 ALIGN8BYTE 处理)。
 *
 * @param[in] sAddr 目标起始地址(8 对齐)
 * @param[in] buff  待写数据
 * @param[in] size  长度(字节, 8 的倍数)
 *
 * @return FLS_STATE_OK             全部 phrase 写入并校验成功
 * @return FLS_STATE_NOT_WRITABLE   某个 phrase 未擦除
 * @return FLS_STATE_PROGRAM_FAIL   编程指令失败
 * @return FLS_STATE_READ_BACK_FAIL 回读校验不一致
 */
Fls_StateType Fee_InternalWriteCheck(Fee_AddressType sAddr, uint8_t *buff, uint32_t size)
{
    Fls_StateType ret = FLS_STATE_UNKNOW;
    hal_status_t  st;

    Fee_InternalErrors = FEE_INTERNAL_ERROR_UNKNOW;
    st = hal_dflash_program((uint32_t)sAddr, buff, size);

    switch (st)
    {
        case HAL_OK:
        {
            ret = FLS_STATE_OK;
            break;
        }
        case HAL_ERR_DFLASH_ERASE:
        {
            ret = FLS_STATE_NOT_WRITABLE;
            Fee_InternalErrors = FEE_INTERNAL_ERROR_WRITE_PHASE_UNEARSE;
            break;
        }
        case HAL_ERR_HARDWARE:
        {
            ret = FLS_STATE_PROGRAM_FAIL;
            Fee_InternalErrors = FEE_INTERNAL_ERROR_WRITE_PHASE_ERROR;
            break;
        }
        case HAL_ERR_DFLASH_VERIFY:
        {
            ret = FLS_STATE_READ_BACK_FAIL;
            Fee_InternalErrors = FEE_INTERNAL_ERROR_WRITE_PHASE_READBACK_ERROR;
            break;
        }
        default:
        {
            ret = FLS_STATE_PROGRAM_FAIL;
            Fee_InternalErrors = FEE_INTERNAL_ERROR_WRITE_PHASE_ERROR;
            break;
        }
    }
    return ret;
}

/**
 * @brief 读取数据(先判空区分"从未写过", 再逐 phrase 验 ECC 后搬运)
 *
 * @details 与 demo 时序一致:
 *          1. 判空 -> 全空说明该块从未写过, 返回 NOT_WRITTEN(fee 据此走
 *             "块不存在"分支, NVM 层据此用 Rom 默认值);
 *          2. 非空 -> hal_dflash_read 逐 phrase CheckEccState 后 memcpy,
 *             任一 phrase ECC 失效报 ECC_ERROR(不把坏数据交给上层)。
 *
 * @param[in]  sAddr 源起始地址
 * @param[out] buff  读出缓冲
 * @param[in]  size  长度(字节)
 *
 * @return FLS_STATE_OK             读取成功
 * @return FLS_STATE_NOT_WRITTEN    目标全空(块从未写过)
 * @return FLS_STATE_ECC_ERROR      ECC 校验失效或读取范围非法
 */
Fls_StateType Fee_InternalReadCheckData(Fee_AddressType sAddr, uint8_t *buff, uint32_t size)
{
    Fls_StateType ret = FLS_STATE_UNKNOW;
    bool          blank = false;

    Fee_InternalErrors = FEE_INTERNAL_ERROR_UNKNOW;

    if ((hal_dflash_verify_blank((uint32_t)sAddr, size, &blank) == HAL_OK) && blank)
    {
        ret = FLS_STATE_NOT_WRITTEN;
        Fee_InternalErrors = FEE_INTERNAL_ERROR_READ_UNWRITE_ERROR;
    }
    else if (hal_dflash_read((uint32_t)sAddr, buff, size) == HAL_OK)
    {
        ret = FLS_STATE_OK;
    }
    else
    {
        ret = FLS_STATE_ECC_ERROR;
        Fee_InternalErrors = FEE_INTERNAL_ERROR_READ_ERROR;
    }
    return ret;
}

/**
 * @brief 擦除一个扇区(1KB, 已空跳过物理擦除, 擦后回读校验)
 *
 * @param[in] earseAddr 扇区内任意地址(hal 层按 1KB 对齐处理)
 *
 * @return FLS_STATE_OK        擦除成功(或本来已空)
 * @return FLS_STATE_ERASE_FAIL 擦除失败或擦后仍不空
 */
Fls_StateType Fee_InternalEarseCheckPhrase(Fee_AddressType earseAddr)
{
    Fls_StateType ret = FLS_STATE_UNKNOW;

    Fee_InternalErrors = FEE_INTERNAL_ERROR_UNKNOW;

    if (hal_dflash_erase((uint32_t)earseAddr) == HAL_OK)
    {
        ret = FLS_STATE_OK;
    }
    else
    {
        ret = FLS_STATE_ERASE_FAIL;
    }
    return ret;
}

/**
 * @brief 计算 CRC8(多项式 0x1D, 初值 0xFF, 终值异或 0xFF)
 *
 * @param[in] sAddr 数据指针(内存任意区域)
 * @param[in] size  长度(字节)
 *
 * @return CRC8 校验值
 */
uint8_t Fee_InternalCalcCrc8(void *sAddr, uint32_t size)
{
    uint8_t  crc = 0xFFU;
    uint8_t *dataPtr = (uint8_t *)sAddr;

    while (size != 0U)
    {
        crc = Fee_CrcTable8[crc ^ *dataPtr];
        ++dataPtr;
        --size;
    }

    crc ^= 0xFFU;   /* 终值异或, 与 demo 一致 */
    return crc;
}
