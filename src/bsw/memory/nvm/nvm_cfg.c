/**
 * @file    nvm_cfg.c
 * @brief   Nvm 配置表 —— 块表(三档 dataset) / 状态机表 / 方法表 / 运行时组装
 *
 * @details 与 nvm_demo/src/nvm_cfg.c 同构, 块定义按 hal_design_DFlash.md
 *          第七节三档策略(初版, 后期随 ECU 需求细化):
 *
 *          | 逻辑块   | 块号 | 类型    | dataset | 数据尺寸 | fee 尺寸(+CRC8) |
 *          |---------|------|---------|---------|---------|----------------|
 *          | ODO     | 0x10 | DATASET | 3       | 8B      | 9              |
 *          | STAT    | 0x20 | DATASET | 3       | 16B     | 17             |
 *          | WINDOW  | 0x30 | DATASET | 3       | 32B     | 33             |
 *          | TPMS    | 0x40 | DATASET | 3       | 16B     | 17             |
 *          | IMMO    | 0x50 | DATASET | 3       | 16B     | 17             |
 *          | EDR     | 0x60 | DATASET | 3       | 128B    | 129            |
 *          | LIGHT   | 0x70 | DATASET | 3       | 16B     | 17             |
 *          | GLOBAL  | 0x80 | DATASET | 3       | 16B     | 17             |
 *          | AC      | 0x90 | DATASET | 3       | 8B      | 9              |
 *          | DTC     | 0xa0 | DATASET | 3       | 256B    | 257            |
 *          | VIN     | 0xb0 | NORMAL  | 1       | 24B     | 25             |
 *          | VARIANT | 0xc0 | NORMAL  | 1       | 8B      | 9              |
 *
 *          缓冲组织: 每块 romBuff(默认值, const)/ramBuff(工作副本)用二维数组
 *          按 dataset 行组织, 比逐数组声明紧凑且语义等价(Buff 表按行取址)。
 *          TempRamBuff 与 RAM 工作副本均按物理存储长度分配，使数据、CRC
 *          和对齐填充位于同一受保护缓冲区内。
 *
 * @note    应用层禁止直接改 romBuff; 默认值语义: 计数类 0x00, 学习/配置类
 *          0xFF(表示"未写/未学习", 上层以此判断首次上电)。
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include "nvm_cfg.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "fee_cfg.h"
#include "nvm_types.h"
#include "fee_internal.h"
#include "nvm_internal.h"
#include "nvm_statemachine.h"

/*******************************************************************************
 * the defines
 ******************************************************************************/

/* rom 默认值全 0xFF 行宏(可组合): 无大括号的平铺标量序列, 供二维数组
 * 初始化器经 C 括号省略规则顺序填充各行。注意 {{0xFF}} 只填第一行/首
 * 字节, 其余元素被零初始化, 与"0xFF=未学习"语义不符, 故用宏显式展开;
 * 且带大括号的嵌套宏作行初始化器会被判"标量多余元素"整段丢弃(编译告警) */
#define ROM8_FF   0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU
#define ROM16_FF  ROM8_FF, ROM8_FF
#define ROM24_FF  ROM8_FF, ROM8_FF, ROM8_FF
#define ROM32_FF  ROM16_FF, ROM16_FF

/*******************************************************************************
 * the globals —— 缓冲区
 ******************************************************************************/

/* ── 高频轮转档 ──────────────────────────────────────────────────── */

/** @brief 里程默认值 0(新车下线) */
const uint8_t nvmOdoRom[3][NVM_ODO_DATA_SIZE_BYTES] = {{0}}; /**< 里程缺省业务数据。 */
uint8_t nvmOdoRam[3][NVM_ODO_STORAGE_SIZE_BYTES]; /**< 里程数据、CRC 与对齐填充。 */

/** @brief 车速/能耗统计默认值 0 */
const uint8_t nvmStatRom[3][NVM_STAT_DATA_SIZE_BYTES] = {{0}}; /**< 统计缺省业务数据。 */
uint8_t nvmStatRam[3][NVM_STAT_STORAGE_SIZE_BYTES]; /**< 统计数据、CRC 与对齐填充。 */

/** @brief 车窗学习值默认 0xFF(未学习) */
const uint8_t nvmWindowRom[3][NVM_WINDOW_DATA_SIZE_BYTES] = {ROM32_FF, ROM32_FF, ROM32_FF}; /**< 车窗缺省业务数据。 */
uint8_t nvmWindowRam[3][NVM_WINDOW_STORAGE_SIZE_BYTES]; /**< 车窗数据、CRC 与对齐填充。 */

/** @brief TPMS 学习默认 0xFF(未学习) */
const uint8_t nvmTpmsRom[3][NVM_TPMS_DATA_SIZE_BYTES] = {ROM16_FF, ROM16_FF, ROM16_FF}; /**< TPMS 缺省业务数据。 */
uint8_t nvmTpmsRam[3][NVM_TPMS_STORAGE_SIZE_BYTES]; /**< TPMS 数据、CRC 与对齐填充。 */

/* ── 安全关键档 ──────────────────────────────────────────────────── */

/** @brief IMMO/安全标志默认 0xFF(未匹配) */
const uint8_t nvmImmoRom[3][NVM_IMMO_DATA_SIZE_BYTES] = {ROM16_FF, ROM16_FF, ROM16_FF}; /**< 防盗缺省业务数据。 */
uint8_t nvmImmoRam[3][NVM_IMMO_STORAGE_SIZE_BYTES]; /**< 防盗数据、CRC 与对齐填充。 */

/** @brief EDR 碰撞记录默认 0(无事件) */
const uint8_t nvmEdrRom[3][NVM_EDR_DATA_SIZE_BYTES] = {{0}}; /**< EDR 缺省业务数据。 */
uint8_t nvmEdrRam[3][NVM_EDR_STORAGE_SIZE_BYTES]; /**< EDR 数据、CRC 与对齐填充。 */

/* ── 低频配置档 ──────────────────────────────────────────────────── */

/** @brief 灯光配置默认 0xFF(未配置, 上层走默认参数) */
const uint8_t nvmLightRom[3][NVM_LIGHT_DATA_SIZE_BYTES] = {ROM16_FF, ROM16_FF, ROM16_FF}; /**< 灯光缺省业务数据。 */
uint8_t nvmLightRam[3][NVM_LIGHT_STORAGE_SIZE_BYTES]; /**< 灯光数据、CRC 与对齐填充。 */

/** @brief BCM 全局配置默认 0xFF(未配置) */
const uint8_t nvmGlobalRom[3][NVM_GLOBAL_DATA_SIZE_BYTES] = {ROM16_FF, ROM16_FF, ROM16_FF}; /**< 全局配置缺省业务数据。 */
uint8_t nvmGlobalRam[3][NVM_GLOBAL_STORAGE_SIZE_BYTES]; /**< 全局配置数据、CRC 与对齐填充。 */

/** @brief AC 记忆默认 0xFF(未记忆) */
const uint8_t nvmAcRom[3][NVM_AC_DATA_SIZE_BYTES] = {ROM8_FF, ROM8_FF, ROM8_FF}; /**< 空调缺省业务数据。 */
uint8_t nvmAcRam[3][NVM_AC_STORAGE_SIZE_BYTES]; /**< 空调数据、CRC 与对齐填充。 */

/** @brief DTC 快照默认 0(无故障码) */
const uint8_t nvmDtcRom[3][NVM_DTC_DATA_SIZE_BYTES] = {{0}, {0}, {0}}; /**< DTC 缺省业务数据。 */
uint8_t nvmDtcRam[3][NVM_DTC_STORAGE_SIZE_BYTES]; /**< DTC 数据、CRC 与对齐填充。 */

/* ── 产线一次写档 ────────────────────────────────────────────────── */

/** @brief VIN 默认 0xFF(产线未写入) */
const uint8_t nvmVinRom[1][NVM_VIN_DATA_SIZE_BYTES] = {ROM24_FF}; /**< VIN 缺省业务数据。 */
uint8_t nvmVinRam[1][NVM_VIN_STORAGE_SIZE_BYTES]; /**< VIN 数据、CRC 与对齐填充。 */

/** @brief 变种编码默认 0xFF(产线未写入) */
const uint8_t nvmVariantRom[1][NVM_VARIANT_DATA_SIZE_BYTES] = {ROM8_FF}; /**< 变种缺省业务数据。 */
uint8_t nvmVariantRam[1][NVM_VARIANT_STORAGE_SIZE_BYTES]; /**< 变种数据、CRC 与对齐填充。 */

/** @brief 可写 DID 快照默认全 0（导入侧靠 magic 判定"有无有效数据"，全 0 即"没有"） */
const uint8_t nvmDidRom[1][NVM_DID_DATA_SIZE_BYTES] = {{0}}; /**< DID 快照缺省业务数据。 */
uint8_t nvmDidRam[1][NVM_DID_STORAGE_SIZE_BYTES]; /**< DID 快照数据、CRC 与对齐填充。 */

/* ── 读写中间暂存 ───────────────────────────────────────────────── */

uint8_t nvmOdoTemp[NVM_ODO_STORAGE_SIZE_BYTES]; /**< 里程读写暂存。 */
uint8_t nvmStatTemp[NVM_STAT_STORAGE_SIZE_BYTES]; /**< 统计读写暂存。 */
uint8_t nvmWindowTemp[NVM_WINDOW_STORAGE_SIZE_BYTES]; /**< 车窗读写暂存。 */
uint8_t nvmTpmsTemp[NVM_TPMS_STORAGE_SIZE_BYTES]; /**< TPMS 读写暂存。 */
uint8_t nvmImmoTemp[NVM_IMMO_STORAGE_SIZE_BYTES]; /**< 防盗读写暂存。 */
uint8_t nvmEdrTemp[NVM_EDR_STORAGE_SIZE_BYTES]; /**< EDR 读写暂存。 */
uint8_t nvmLightTemp[NVM_LIGHT_STORAGE_SIZE_BYTES]; /**< 灯光读写暂存。 */
uint8_t nvmGlobalTemp[NVM_GLOBAL_STORAGE_SIZE_BYTES]; /**< 全局配置读写暂存。 */
uint8_t nvmAcTemp[NVM_AC_STORAGE_SIZE_BYTES]; /**< 空调读写暂存。 */
uint8_t nvmDtcTemp[NVM_DTC_STORAGE_SIZE_BYTES]; /**< DTC 读写暂存。 */
uint8_t nvmVinTemp[NVM_VIN_STORAGE_SIZE_BYTES]; /**< VIN 读写暂存。 */
uint8_t nvmVariantTemp[NVM_VARIANT_STORAGE_SIZE_BYTES]; /**< 变种读写暂存。 */
uint8_t nvmDidTemp[NVM_DID_STORAGE_SIZE_BYTES]; /**< DID 快照读写暂存。 */

/* ── 块运行时信息(状态机维护) ───────────────────────────────────── */

Nvm_BlockInfoType nvmOdoInfo[3];
Nvm_BlockInfoType nvmStatInfo[3];
Nvm_BlockInfoType nvmWindowInfo[3];
Nvm_BlockInfoType nvmTpmsInfo[3];
Nvm_BlockInfoType nvmImmoInfo[3];
Nvm_BlockInfoType nvmEdrInfo[3];
Nvm_BlockInfoType nvmLightInfo[3];
Nvm_BlockInfoType nvmGlobalInfo[3];
Nvm_BlockInfoType nvmAcInfo[3];
Nvm_BlockInfoType nvmDtcInfo[3];
Nvm_BlockInfoType nvmVinInfo[1];
Nvm_BlockInfoType nvmVariantInfo[1];
Nvm_BlockInfoType nvmDidInfo[1];

/*******************************************************************************
 * the globals —— Buff 表(rom/ram 逐 dataset 配对)
 ******************************************************************************/

const Nvm_BlockBuffType nvmOdoBuff[3] =
{
    {nvmOdoRom[0], nvmOdoRam[0]},
    {nvmOdoRom[1], nvmOdoRam[1]},
    {nvmOdoRom[2], nvmOdoRam[2]},
};

const Nvm_BlockBuffType nvmStatBuff[3] =
{
    {nvmStatRom[0], nvmStatRam[0]},
    {nvmStatRom[1], nvmStatRam[1]},
    {nvmStatRom[2], nvmStatRam[2]},
};

const Nvm_BlockBuffType nvmWindowBuff[3] =
{
    {nvmWindowRom[0], nvmWindowRam[0]},
    {nvmWindowRom[1], nvmWindowRam[1]},
    {nvmWindowRom[2], nvmWindowRam[2]},
};

const Nvm_BlockBuffType nvmTpmsBuff[3] =
{
    {nvmTpmsRom[0], nvmTpmsRam[0]},
    {nvmTpmsRom[1], nvmTpmsRam[1]},
    {nvmTpmsRom[2], nvmTpmsRam[2]},
};

const Nvm_BlockBuffType nvmImmoBuff[3] =
{
    {nvmImmoRom[0], nvmImmoRam[0]},
    {nvmImmoRom[1], nvmImmoRam[1]},
    {nvmImmoRom[2], nvmImmoRam[2]},
};

const Nvm_BlockBuffType nvmEdrBuff[3] =
{
    {nvmEdrRom[0], nvmEdrRam[0]},
    {nvmEdrRom[1], nvmEdrRam[1]},
    {nvmEdrRom[2], nvmEdrRam[2]},
};

const Nvm_BlockBuffType nvmLightBuff[3] =
{
    {nvmLightRom[0], nvmLightRam[0]},
    {nvmLightRom[1], nvmLightRam[1]},
    {nvmLightRom[2], nvmLightRam[2]},
};

const Nvm_BlockBuffType nvmGlobalBuff[3] =
{
    {nvmGlobalRom[0], nvmGlobalRam[0]},
    {nvmGlobalRom[1], nvmGlobalRam[1]},
    {nvmGlobalRom[2], nvmGlobalRam[2]},
};

const Nvm_BlockBuffType nvmAcBuff[3] =
{
    {nvmAcRom[0], nvmAcRam[0]},
    {nvmAcRom[1], nvmAcRam[1]},
    {nvmAcRom[2], nvmAcRam[2]},
};

const Nvm_BlockBuffType nvmDtcBuff[3] =
{
    {nvmDtcRom[0], nvmDtcRam[0]},
    {nvmDtcRom[1], nvmDtcRam[1]},
    {nvmDtcRom[2], nvmDtcRam[2]},
};

const Nvm_BlockBuffType nvmVinBuff[1] =
{
    {nvmVinRom[0], nvmVinRam[0]},
};

const Nvm_BlockBuffType nvmVariantBuff[1] =
{
    {nvmVariantRom[0], nvmVariantRam[0]},
};

const Nvm_BlockBuffType nvmDidBuff[1] =
{
    {nvmDidRom[0], nvmDidRam[0]},
};

/*******************************************************************************
 * the globals —— 块描述表(blockItems)与块表
 ******************************************************************************/

/**
 * @brief 逻辑块描述表
 * @note  字段顺序: number/dataSize/type/datasetNum/immediate/crc/priority/
 *        buff/info/tempRamBuff; priority: 安全 9 > 高频 2 > 低频 4 > 产线 6
 *        (队列调度用, 数值沿用 demo 语义); immediate 沿用 demo 全 true ——
 *        请求受理后即由 MainFunction 推进, 不额外排队等待。
 */
const Nvm_BlockItemType blockItems[NVM_BLOCK_NUM] =
{
    /* ── 高频轮转档 ── */
    { NVM_BLOCK_ODO_DATASET0, NVM_ODO_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 2, nvmOdoBuff, nvmOdoInfo, nvmOdoTemp },
    { NVM_BLOCK_STAT_DATASET0, NVM_STAT_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 2, nvmStatBuff, nvmStatInfo, nvmStatTemp },
    { NVM_BLOCK_WINDOW_DATASET0, NVM_WINDOW_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 2, nvmWindowBuff, nvmWindowInfo, nvmWindowTemp },
    { NVM_BLOCK_TPMS_DATASET0, NVM_TPMS_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 2, nvmTpmsBuff, nvmTpmsInfo, nvmTpmsTemp },
    /* ── 安全关键档(TMR) ── */
    { NVM_BLOCK_IMMO_DATASET0, NVM_IMMO_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 9, nvmImmoBuff, nvmImmoInfo, nvmImmoTemp },
    { NVM_BLOCK_EDR_DATASET0, NVM_EDR_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 9, nvmEdrBuff, nvmEdrInfo, nvmEdrTemp },
    /* ── 低频配置档 ── */
    { NVM_BLOCK_LIGHT_DATASET0, NVM_LIGHT_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 4, nvmLightBuff, nvmLightInfo, nvmLightTemp },
    { NVM_BLOCK_GLOBAL_DATASET0, NVM_GLOBAL_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 4, nvmGlobalBuff, nvmGlobalInfo, nvmGlobalTemp },
    { NVM_BLOCK_AC_DATASET0, NVM_AC_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 4, nvmAcBuff, nvmAcInfo, nvmAcTemp },
    { NVM_BLOCK_DTC_DATASET0, NVM_DTC_DATA_SIZE_BYTES, NVM_BLOCK_DATASET, 3, true, NVM_CRC8, 4, nvmDtcBuff, nvmDtcInfo, nvmDtcTemp },
    /* ── 产线一次写档 ── */
    { NVM_BLOCK_VIN_DATASET0, NVM_VIN_DATA_SIZE_BYTES, NVM_BLOCK_NORMAL, 1, true, NVM_CRC8, 6, nvmVinBuff, nvmVinInfo, nvmVinTemp },
    { NVM_BLOCK_VARIANT_DATASET0, NVM_VARIANT_DATA_SIZE_BYTES, NVM_BLOCK_NORMAL, 1, true, NVM_CRC8, 6, nvmVariantBuff, nvmVariantInfo, nvmVariantTemp },
    { NVM_BLOCK_DID_DATASET0, NVM_DID_DATA_SIZE_BYTES, NVM_BLOCK_NORMAL, 1, true, NVM_CRC8, 6, nvmDidBuff, nvmDidInfo, nvmDidTemp },
};

/* RAM 镜像缓冲与临时缓冲的尺寸必须与块表声明的 STORAGE_SIZE 一致：
 * 少一字节 ⇒ 搬运时越界；多一字节 ⇒ RAM 白占且物理块写不满。
 * 断言消息用 ASCII 英文（IAR 执行字符集是 ASCII，中文会显示成 ???）。 */
_Static_assert(sizeof(nvmOdoRam[0]) == NVM_ODO_STORAGE_SIZE_BYTES, "nvmOdoRam size != NVM_ODO_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmStatRam[0]) == NVM_STAT_STORAGE_SIZE_BYTES, "nvmStatRam size != NVM_STAT_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmWindowRam[0]) == NVM_WINDOW_STORAGE_SIZE_BYTES, "nvmWindowRam size != NVM_WINDOW_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmTpmsRam[0]) == NVM_TPMS_STORAGE_SIZE_BYTES, "nvmTpmsRam size != NVM_TPMS_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmImmoRam[0]) == NVM_IMMO_STORAGE_SIZE_BYTES, "nvmImmoRam size != NVM_IMMO_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmEdrRam[0]) == NVM_EDR_STORAGE_SIZE_BYTES, "nvmEdrRam size != NVM_EDR_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmLightRam[0]) == NVM_LIGHT_STORAGE_SIZE_BYTES, "nvmLightRam size != NVM_LIGHT_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmGlobalRam[0]) == NVM_GLOBAL_STORAGE_SIZE_BYTES, "nvmGlobalRam size != NVM_GLOBAL_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmAcRam[0]) == NVM_AC_STORAGE_SIZE_BYTES, "nvmAcRam size != NVM_AC_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmDtcRam[0]) == NVM_DTC_STORAGE_SIZE_BYTES, "nvmDtcRam size != NVM_DTC_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmVinRam[0]) == NVM_VIN_STORAGE_SIZE_BYTES, "nvmVinRam size != NVM_VIN_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmVariantRam[0]) == NVM_VARIANT_STORAGE_SIZE_BYTES, "nvmVariantRam size != NVM_VARIANT_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmDidRam[0]) == NVM_DID_STORAGE_SIZE_BYTES, "nvmDidRam size != NVM_DID_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmOdoTemp) == NVM_ODO_STORAGE_SIZE_BYTES, "nvmOdoTemp size != NVM_ODO_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmStatTemp) == NVM_STAT_STORAGE_SIZE_BYTES, "nvmStatTemp size != NVM_STAT_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmWindowTemp) == NVM_WINDOW_STORAGE_SIZE_BYTES, "nvmWindowTemp size != NVM_WINDOW_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmTpmsTemp) == NVM_TPMS_STORAGE_SIZE_BYTES, "nvmTpmsTemp size != NVM_TPMS_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmImmoTemp) == NVM_IMMO_STORAGE_SIZE_BYTES, "nvmImmoTemp size != NVM_IMMO_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmEdrTemp) == NVM_EDR_STORAGE_SIZE_BYTES, "nvmEdrTemp size != NVM_EDR_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmLightTemp) == NVM_LIGHT_STORAGE_SIZE_BYTES, "nvmLightTemp size != NVM_LIGHT_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmGlobalTemp) == NVM_GLOBAL_STORAGE_SIZE_BYTES, "nvmGlobalTemp size != NVM_GLOBAL_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmAcTemp) == NVM_AC_STORAGE_SIZE_BYTES, "nvmAcTemp size != NVM_AC_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmDtcTemp) == NVM_DTC_STORAGE_SIZE_BYTES, "nvmDtcTemp size != NVM_DTC_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmVinTemp) == NVM_VIN_STORAGE_SIZE_BYTES, "nvmVinTemp size != NVM_VIN_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmVariantTemp) == NVM_VARIANT_STORAGE_SIZE_BYTES, "nvmVariantTemp size != NVM_VARIANT_STORAGE_SIZE_BYTES");
_Static_assert(sizeof(nvmDidTemp) == NVM_DID_STORAGE_SIZE_BYTES, "nvmDidTemp size != NVM_DID_STORAGE_SIZE_BYTES");

/* ★★ 2026-10-21（M1-02「三备份」）：**每个 DATASET 块必须至少 3 份副本**。
 *
 * 为什么写成编译期断言而不是文档约定：
 *   副本数只体现在两处 —— `blockItems[].datasetNum` 与 Buff 数组维度，
 *   两者不一致或被人顺手改小，编译和运行都不报错（只会"少一份冗余"），
 *   属于典型的**静默退化**。断言让"降副本"必须显式改这一行并说明理由。
 *
 * 注意：三备份解决「单份写坏/被踩」，**不解决「布局格式变更」**——
 *   格式一变，3 份同时失效（同向失效）。格式问题见 M1-02 的 01 §2。
 */
#define NVM_MIN_DATASET_COPIES  (3U)
/* 每个 dataset 至少 3 份副本：单份被擦写打断时可从另两份恢复。
 * 注意它**不防**布局格式变更 —— 格式一变三份同时失效。 */
_Static_assert((sizeof(nvmOdoBuff)    / sizeof(nvmOdoBuff[0]))    >= NVM_MIN_DATASET_COPIES, "nvmOdoBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmStatBuff)   / sizeof(nvmStatBuff[0]))   >= NVM_MIN_DATASET_COPIES, "nvmStatBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmWindowBuff) / sizeof(nvmWindowBuff[0])) >= NVM_MIN_DATASET_COPIES, "nvmWindowBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmTpmsBuff)   / sizeof(nvmTpmsBuff[0]))   >= NVM_MIN_DATASET_COPIES, "nvmTpmsBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmImmoBuff)   / sizeof(nvmImmoBuff[0]))   >= NVM_MIN_DATASET_COPIES, "nvmImmoBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmEdrBuff)    / sizeof(nvmEdrBuff[0]))    >= NVM_MIN_DATASET_COPIES, "nvmEdrBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmLightBuff)  / sizeof(nvmLightBuff[0]))  >= NVM_MIN_DATASET_COPIES, "nvmLightBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmGlobalBuff) / sizeof(nvmGlobalBuff[0])) >= NVM_MIN_DATASET_COPIES, "nvmGlobalBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmAcBuff)     / sizeof(nvmAcBuff[0]))     >= NVM_MIN_DATASET_COPIES, "nvmAcBuff copies < NVM_MIN_DATASET_COPIES");
_Static_assert((sizeof(nvmDtcBuff)    / sizeof(nvmDtcBuff[0]))    >= NVM_MIN_DATASET_COPIES, "nvmDtcBuff copies < NVM_MIN_DATASET_COPIES");

/* ★ 2026-10-21：`info[]` 的维度必须**严格等于** `blockItems[].datasetNum`。
 *
 * 与上面的"副本数 >= 3"不同，这条是**等号**：少一格 ⇒ 初始化时 `info[datasetIdx]`
 * 越界写（我本轮扩到 3 副本时就漏改过 4 个 `info[2]`）；多一格 ⇒ 白占 RAM。
 * 两个方向都是静默错误，只有编译期等号断言能一次抓住。
 */
/* info[] 维度必须**严格等于** blockItems[].datasetNum（等号，不是 >=）：
 * 少一格 ⇒ 初始化时 info[datasetIdx] 越界写；多一格 ⇒ 白占 RAM。
 * 两个方向都是静默错误，只有编译期等号断言能一次抓住。 */
_Static_assert((sizeof(nvmOdoInfo)    / sizeof(nvmOdoInfo[0]))    == 3U, "nvmOdoInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmStatInfo)   / sizeof(nvmStatInfo[0]))   == 3U, "nvmStatInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmWindowInfo) / sizeof(nvmWindowInfo[0])) == 3U, "nvmWindowInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmTpmsInfo)   / sizeof(nvmTpmsInfo[0]))   == 3U, "nvmTpmsInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmImmoInfo)   / sizeof(nvmImmoInfo[0]))   == 3U, "nvmImmoInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmEdrInfo)    / sizeof(nvmEdrInfo[0]))    == 3U, "nvmEdrInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmLightInfo)  / sizeof(nvmLightInfo[0]))  == 3U, "nvmLightInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmGlobalInfo) / sizeof(nvmGlobalInfo[0])) == 3U, "nvmGlobalInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmAcInfo)     / sizeof(nvmAcInfo[0]))     == 3U, "nvmAcInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmDtcInfo)    / sizeof(nvmDtcInfo[0]))    == 3U, "nvmDtcInfo dim != 3 (datasetNum)");
_Static_assert((sizeof(nvmVinInfo)    / sizeof(nvmVinInfo[0]))    == 1U, "nvmVinInfo dim != 1 (datasetNum)");
_Static_assert((sizeof(nvmVariantInfo)/ sizeof(nvmVariantInfo[0]))== 1U, "nvmVariantInfo dim != 1 (datasetNum)");
_Static_assert((sizeof(nvmDidInfo)/ sizeof(nvmDidInfo[0]))== 1U, "nvmDidInfo dim != 1 (datasetNum)");

/** @brief 块表聚合(单张表) */
const Nvm_BlockType blockTable[1] =
{
    NVM_BLOCK_NUM,
    blockItems,
};

/**
 * @brief 状态机表(索引 = Nvm_stateType 数值, 与 nvm_statemachine.c 对应)
 * @note  表项函数由 nvm 中间件提供, 此处仅按 demo 顺序组装, 勿调换
 */
const Nvm_StateMachineType stateMachine[] =
{
    {NULL,                            NULL},                        /* UNINIT   */
    {NULL,                            Nvm_StateMachine_Idle},       /* IDLE     */
    {Nvm_StateMachine_Read_Entry,     Nvm_StateMachine_Read},       /* READ     */
    {Nvm_StateMachine_Write_Entry,    Nvm_StateMachine_Write},      /* WRITE    */
    {Nvm_StateMachine_ReadAll_Entry,  Nvm_StateMachine_ReadAll},    /* READALL  */
    {Nvm_StateMachine_WriteAll_Entry, Nvm_StateMachine_WriteAll},   /* WRITEALL */
    {Nvm_StateMachine_Erase_Entry,    Nvm_StateMachine_Erase},      /* ERASE    */
    {Nvm_StateMachine_EraseAll_Entry, Nvm_StateMachine_EraseAll},   /* ERASEALL */
    {NULL,                            NULL},                        /* INVALID  */
};

/**
 * @brief 硬件方法表 —— nvm 中间件唯一下层挂钩, 全部转发到 fee
 * @note  crc8 直接复用 Fee_InternalCalcCrc8(纯计算, 与 fee 侧校验一致)
 */
const Nvm_MethodType method =
{
    Nvm_WriteMethod,
    Nvm_ReadMethod,
    Fee_InternalCalcCrc8,
    Nvm_GetJobResult,
    Nvm_GetFeeStatus,
};

/* ── 运行时对象(队列/job 状态机) ───────────────────────────────── */

Nvm_QueueMemberType members[NVM_QUEUE_NUM];     /**< 请求队列成员池 */

Nvm_QueueType queue =
{
    0,                  /**< 队列头索引 */
    NVM_QUEUE_NUM,
    members,
};

Nvm_EraseJobType          eraseJob;             /**< 单块擦除 job */
Nvm_ReadJobType           readJob;              /**< 单块读 job */
Nvm_WriteJobType          writeJob;             /**< 单块写 job */
Nvm_ReadAllJobType        readAllJob;           /**< 全块读 job */
Nvm_WriteAllJobType       writeAllJob;          /**< 全块写 job */
Nvm_EraseAllJobType       eraseAllJob;          /**< 全块擦除 job */
Nvm_ImmediateReadJobType  immediateReadJob;     /**< 立即读 job */
Nvm_ImmediateWriteJobType immediateWriteJob;    /**< 立即写 job */

/** @brief nvm 主运行时(初值 UNINIT, 由 Nvm_Configure 进入状态机) */
Nvm_RunTimeType runtime =
{
    NVM_STATE_UNINIT,
    NVM_STATE_UNINIT,
    &queue,
    &eraseJob,
    &readJob,
    &writeJob,
    &readAllJob,
    &writeAllJob,
    &eraseAllJob,
    &immediateReadJob,
    &immediateWriteJob,
};

/** @brief nvm 对象(顶层聚合, main 层唯一入口) */
const NvmType nvm =
{
    blockTable,
    stateMachine,
    &method,
    &runtime,
};
