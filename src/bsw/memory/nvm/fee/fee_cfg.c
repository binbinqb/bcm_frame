/**
 * @file    fee_cfg.c
 * @brief   Fee 配置表 —— 扇区表 / 块表 / 方法表 / 运行时对象组装(纯数据, 零函数)
 *
 * @details 与 nvm_demo/src/fee_cfg.c 同构, 差异:
 *          1. 不再 include "mcu.h" —— 5 个硬件方法全部经 fee_internal(hal_dflash),
 *             本文件与 SDK 零接触(分层: fee -> fee_internal -> hal_dflash -> SDK);
 *          2. 扇区表按 hal_design_DFlash.md 第七节: NVM 分区 32KB,
 *             bank A = 0x10000000~0x10004000, bank B = 0x10004000~0x10008000,
 *             各 16 个 1KB 扇区(eraseSectionNum), demo 为 2×12KB;
 *          3. 块表按 BCM 三档 dataset 策略(见 fee_cfg.h), 共 28 个物理块实例。
 *
 * @note    fee 块尺寸 = nvm 数据尺寸 + CRC8(1B); 芯片 DFlash 实际容量由出厂
 *          EEE partition 决定(样片 128KB), NVM 只占前 32KB, 与 partition 无关。
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include "fee_cfg.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "fee_extra.h"
#include "fee_jobs.h"
#include "fee_sector.h"
#include "fee_internal.h"
#include "hal_dflash.h"

/*******************************************************************************
 * the defines
 ******************************************************************************/

/*******************************************************************************
 * the globals
 ******************************************************************************/

/**
 * @brief fee 块配置表: {块号, fee 尺寸(=nvm 尺寸+CRC8)}
 * @note  顺序与 nvm_cfg.c 的 blockItems 逻辑块×dataset 展开顺序一致
 */
const Fee_BlockConfigType Fee_BlockCfg[FEE_BLOCK_NUM] =
{
    /* ODO 8B ×3 */
    { FEE_BLOCK_ODO_DATASET0, NVM_ODO_USE_SIZE_BYTES },
    { FEE_BLOCK_ODO_DATASET1, NVM_ODO_USE_SIZE_BYTES },
    { FEE_BLOCK_ODO_DATASET2, NVM_ODO_USE_SIZE_BYTES },
    /* STAT 16B ×3 */
    { FEE_BLOCK_STAT_DATASET0, NVM_STAT_USE_SIZE_BYTES },
    { FEE_BLOCK_STAT_DATASET1, NVM_STAT_USE_SIZE_BYTES },
    { FEE_BLOCK_STAT_DATASET2, NVM_STAT_USE_SIZE_BYTES },
    /* WINDOW 32B ×3 */
    { FEE_BLOCK_WINDOW_DATASET0, NVM_WINDOW_USE_SIZE_BYTES },
    { FEE_BLOCK_WINDOW_DATASET1, NVM_WINDOW_USE_SIZE_BYTES },
    { FEE_BLOCK_WINDOW_DATASET2, NVM_WINDOW_USE_SIZE_BYTES },
    /* TPMS 16B ×3 */
    { FEE_BLOCK_TPMS_DATASET0, NVM_TPMS_USE_SIZE_BYTES },
    { FEE_BLOCK_TPMS_DATASET1, NVM_TPMS_USE_SIZE_BYTES },
    { FEE_BLOCK_TPMS_DATASET2, NVM_TPMS_USE_SIZE_BYTES },
    /* IMMO 16B ×3 */
    { FEE_BLOCK_IMMO_DATASET0, NVM_IMMO_USE_SIZE_BYTES },
    { FEE_BLOCK_IMMO_DATASET1, NVM_IMMO_USE_SIZE_BYTES },
    { FEE_BLOCK_IMMO_DATASET2, NVM_IMMO_USE_SIZE_BYTES },
    /* EDR 128B ×3 */
    { FEE_BLOCK_EDR_DATASET0, NVM_EDR_USE_SIZE_BYTES },
    { FEE_BLOCK_EDR_DATASET1, NVM_EDR_USE_SIZE_BYTES },
    { FEE_BLOCK_EDR_DATASET2, NVM_EDR_USE_SIZE_BYTES },
    /* LIGHT 16B ×3 */
    { FEE_BLOCK_LIGHT_DATASET0, NVM_LIGHT_USE_SIZE_BYTES },
    { FEE_BLOCK_LIGHT_DATASET1, NVM_LIGHT_USE_SIZE_BYTES },
    { FEE_BLOCK_LIGHT_DATASET2, NVM_LIGHT_USE_SIZE_BYTES },
    /* GLOBAL 16B ×3 */
    { FEE_BLOCK_GLOBAL_DATASET0, NVM_GLOBAL_USE_SIZE_BYTES },
    { FEE_BLOCK_GLOBAL_DATASET1, NVM_GLOBAL_USE_SIZE_BYTES },
    { FEE_BLOCK_GLOBAL_DATASET2, NVM_GLOBAL_USE_SIZE_BYTES },
    /* AC 8B ×3 */
    { FEE_BLOCK_AC_DATASET0, NVM_AC_USE_SIZE_BYTES },
    { FEE_BLOCK_AC_DATASET1, NVM_AC_USE_SIZE_BYTES },
    { FEE_BLOCK_AC_DATASET2, NVM_AC_USE_SIZE_BYTES },
    /* DTC 256B ×3 */
    { FEE_BLOCK_DTC_DATASET0, NVM_DTC_USE_SIZE_BYTES },
    { FEE_BLOCK_DTC_DATASET1, NVM_DTC_USE_SIZE_BYTES },
    { FEE_BLOCK_DTC_DATASET2, NVM_DTC_USE_SIZE_BYTES },
    /* VIN 24B ×1 */
    { FEE_BLOCK_VIN_DATASET0, NVM_VIN_USE_SIZE_BYTES },
    /* VARIANT 8B ×1 */
    { FEE_BLOCK_VARIANT_DATASET0, NVM_VARIANT_USE_SIZE_BYTES },
    /* 可写 DID 快照 128B ×1 */
    { FEE_BLOCK_DID_DATASET0, NVM_DID_USE_SIZE_BYTES },
};

/** @brief fee 块运行时信息(搜索地址/余量, Fee_Init 重建) */
Fee_BlockInfoType Fee_BlockInfo[FEE_BLOCK_NUM];

/** @brief fee 块对象表: cfg 与 info 逐项配对 */
const Fee_BlockType Fee_Block[FEE_BLOCK_NUM] =
{
    { &Fee_BlockCfg[0],  &Fee_BlockInfo[0]  },
    { &Fee_BlockCfg[1],  &Fee_BlockInfo[1]  },
    { &Fee_BlockCfg[2],  &Fee_BlockInfo[2]  },
    { &Fee_BlockCfg[3],  &Fee_BlockInfo[3]  },
    { &Fee_BlockCfg[4],  &Fee_BlockInfo[4]  },
    { &Fee_BlockCfg[5],  &Fee_BlockInfo[5]  },
    { &Fee_BlockCfg[6],  &Fee_BlockInfo[6]  },
    { &Fee_BlockCfg[7],  &Fee_BlockInfo[7]  },
    { &Fee_BlockCfg[8],  &Fee_BlockInfo[8]  },
    { &Fee_BlockCfg[9],  &Fee_BlockInfo[9]  },
    { &Fee_BlockCfg[10], &Fee_BlockInfo[10] },
    { &Fee_BlockCfg[11], &Fee_BlockInfo[11] },
    { &Fee_BlockCfg[12], &Fee_BlockInfo[12] },
    { &Fee_BlockCfg[13], &Fee_BlockInfo[13] },
    { &Fee_BlockCfg[14], &Fee_BlockInfo[14] },
    { &Fee_BlockCfg[15], &Fee_BlockInfo[15] },
    { &Fee_BlockCfg[16], &Fee_BlockInfo[16] },
    { &Fee_BlockCfg[17], &Fee_BlockInfo[17] },
    { &Fee_BlockCfg[18], &Fee_BlockInfo[18] },
    { &Fee_BlockCfg[19], &Fee_BlockInfo[19] },
    { &Fee_BlockCfg[20], &Fee_BlockInfo[20] },
    { &Fee_BlockCfg[21], &Fee_BlockInfo[21] },
    { &Fee_BlockCfg[22], &Fee_BlockInfo[22] },
    { &Fee_BlockCfg[23], &Fee_BlockInfo[23] },
    { &Fee_BlockCfg[24], &Fee_BlockInfo[24] },
    { &Fee_BlockCfg[25], &Fee_BlockInfo[25] },
    { &Fee_BlockCfg[26], &Fee_BlockInfo[26] },
    { &Fee_BlockCfg[27], &Fee_BlockInfo[27] },
    { &Fee_BlockCfg[28], &Fee_BlockInfo[28] },   /* LIGHT dataset2 */
    { &Fee_BlockCfg[29], &Fee_BlockInfo[29] },   /* GLOBAL dataset2 */
    { &Fee_BlockCfg[30], &Fee_BlockInfo[30] },   /* AC dataset2 */
    { &Fee_BlockCfg[31], &Fee_BlockInfo[31] },   /* DTC dataset2 */
    { &Fee_BlockCfg[32], &Fee_BlockInfo[32] },   /* DID snapshot */
};

/** @brief 扇区运行时信息(状态/搜索地址, Fee_Init 重建) */
Fee_SectorInfoType Fee_SectorInfo[FEE_SECTOR_NUM];

/**
 * @brief 扇区(bank)配置表: {起始地址, 结束地址, 1KB 扇区数, info}
 * @note  bank A/B 等大是 fee swap GC 的前提, 勿改单边容量
 */
static Fee_SectorConfigType Fee_SectorCfg[FEE_SECTOR_NUM];

/**
 * @brief 绑定运行期 DFlash 边界，供 Fee_Configure 在任何介质访问前调用。
 * @param obj 需要配置的 Fee 实例。
 * @return false 表示容量不足或地址无效；自定义后端由调用方提供布局。
 */
bool Fee_BindLayout(const FeeType *obj)
{
    uint16_t i;
    uint32_t base;
    if (obj != &fee) { return true; }
    base = hal_dflash_base();
    if ((base == 0U) || (base > UINT32_MAX - NVM_RESERVED_OFFSET) ||
        (hal_dflash_size() < FEE_SECTOR_NUM * NVM_GROUP_BYTES)) { return false; }
    for (i = 0U; i < FEE_SECTOR_NUM; ++i)
    {
        uint32_t start = base + (uint32_t)i * NVM_GROUP_BYTES;
        Fee_SectorCfg[i].startAddr = (Fee_AddressType)(uintptr_t)start;
        Fee_SectorCfg[i].endAddr = (Fee_AddressType)(uintptr_t)(start + NVM_GROUP_BYTES);
        Fee_SectorCfg[i].eraseSectionNum = NVM_GROUP_BYTES / FEE_SECTION_LENGTH;
        Fee_SectorCfg[i].info = &Fee_SectorInfo[i];
    }
    return true;
}

/** @brief fee 扇区聚合对象 */
const Fee_SectorType Fee_Sector =
{
    FEE_SECTOR_NUM,
    &Fee_SectorCfg[0],
    FEE_BLOCK_NUM,
    &Fee_Block[0],
};

/**
 * @brief 硬件方法表 —— fee 中间件唯一硬件挂钩, 全部走 fee_internal(hal_dflash)
 * @note  函数指针顺序固定: write/read/erase/isWriteable/crc8, 勿调换
 */
const Fee_MethodType Fee_FlsMethod =
{
    Fee_InternalWriteCheck,
    Fee_InternalReadCheckData,
    Fee_InternalEarseCheckPhrase,
    Fee_InternalIsWriteable,
    Fee_InternalCalcCrc8,
};

/** @brief 系统 job 控制块(GC/初始化内部使用) */
Fee_JobControlBlockType Fee_sysJob =
{
    FEE_JOB_UNLOCK,
    0x0000u,
    0x0000u,
    FEE_JOB_OP_UNDEFINE,
    NULL,
    NULL,
};

/** @brief 用户 job 控制块(Read/Write 请求入口) */
Fee_JobControlBlockType Fee_userJob =
{
    FEE_JOB_UNLOCK,
    0x0000u,
    0x0000u,
    FEE_JOB_OP_UNDEFINE,
    NULL,
    NULL,
};

/** @brief job 管理对象 */
Fee_JobsType Fee_JobCfg =
{
    false,
    &Fee_userJob,
    &Fee_sysJob,
};

/** @brief 当前执行 job 控制块 */
Fee_JobControlBlockType Fee_JobControlBlock =
{
    FEE_JOB_UNLOCK,
    0u,
    0u,
    FEE_JOB_OP_UNDEFINE,
    NULL,
    NULL,
};

/** @brief GC(扇区搬运)运行时 */
Fee_GcRuntimeType Fee_GcRuntime =
{
    FEE_GC_INIT,
    FEE_GC_COPY_WRITE_MARK,
    NULL,
    0u,
    NULL,
    NULL,
    NULL,
    FEE_GC_STATE_NO_ERROR,
};

/** @brief fee 主运行时(初值置错误态, 由 Fee_Configure 切入初始化 FSM) */
Fee_RunTimeType Fee_Runtime =
{
    FEE_MAIN_FUN_FSM_ERROR,
    FEE_INITIALIZATION_ERROR,
    &Fee_JobCfg,
    NULL,
    &Fee_JobControlBlock,
    &Fee_GcRuntime,
    FEE_JOB_RESULT_OK,
};

/** @brief fee 运行时工作缓冲 */
uint8_t Fee_RuntimeCache[NVM_MAX_STORAGE_SIZE_BYTES]; /**< GC 最大物理块工作缓冲。 */

/* GC 时要把整个物理块搬进工作缓冲；缓冲小于最大块 ⇒ 搬运时越界写。
 * 断言消息用 ASCII 英文（IAR 执行字符集是 ASCII，中文会显示成 ???）。 */
_Static_assert(sizeof(Fee_RuntimeCache) >= NVM_DTC_STORAGE_SIZE_BYTES,
               "Fee_RuntimeCache < NVM_DTC_STORAGE_SIZE_BYTES");

/** @brief fee 对象(顶层聚合, main 层唯一入口) */
const FeeType fee =
{
    &Fee_Sector,
    &Fee_FlsMethod,
    &Fee_Runtime,
    (void *)&Fee_RuntimeCache[0],
};
