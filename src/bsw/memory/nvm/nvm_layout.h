/**
 * @file    nvm_layout.h
 * @brief   NVM 与 Fee 共用的持久化块尺寸契约。
 * @details 本文件集中定义业务数据长度、CRC 后有效长度和 8 字节对齐后的
 *          物理存储长度。NVM RAM、临时缓冲、Fee 块表和 GC 缓存必须只引用
 *          这些常量，避免同一尺寸在多个配置文件中重复手写。
 */

#ifndef NVM_LAYOUT_H
#define NVM_LAYOUT_H

#define FEE_SECTOR_NUM 3U

/**
 * @brief DFlash 分区偏移与尺寸，单位字节，全部相对 DFlash 基址。
 * @details **本枚举是 DFlash 分区的唯一权威来源**。NvM（三份备份）与 Boot 的
 *          AB 状态（PARAM，两扇区）共用这一片介质，任何一方都不得在本文件之外
 *          另写绝对地址，否则两处一旦各行其是就会互相擦除。
 *
 *          **全部偏移都落在低 128 KB 窗口内**，这不是凑巧：出厂 partition 决定
 *          EEE 是否使能，运行期不可改（见 @ref hal_dflash_is_eee）。EEE 使能时
 *          DFlash 仅低 128 KB 可编程，未使能时才是完整 256 KB。把分区钉在低
 *          128 KB，**两种出厂配置下地址都成立**；若按"介质末尾"定位，换一颗
 *          EEE 配置不同的片子就会把已写入的 AB 状态读丢。
 *
 *          当前占用与空档：
 *          @code
 *          偏移        大小      用途
 *          0x00000     12 KB     NvM 备份 0
 *          0x03000     12 KB     NvM 备份 1
 *          0x06000     12 KB     NvM 备份 2
 *          0x09000     90 KB     预留（标定 / 日志，暂未分配）
 *          0x1F800      1 KB     AB 状态记录槽 A
 *          0x1FC00      1 KB     AB 状态记录槽 B
 *          0x20000    128 KB     高半区：EEE 占用或未用
 *          @endcode
 *
 * @note 0x1F800 / 0x1FC00 与参考实现 `H:/frame` 的绝对地址
 *       `0x1001F800` / `0x1001FC00` 逐字节等价（基址固定 0x10000000），
 *       所以 `bootif_param` 移植时地址不需要换算。
 */
enum
{
	NVM_GROUP_BYTES = 0x3000U, /**< 单份 NvM 备份占用 12 KB。 */
	NVM_GROUP0_OFFSET = 0U, /**< 备份 0 起始偏移。 */
	NVM_GROUP1_OFFSET = 0x3000U, /**< 备份 1 起始偏移。 */
	NVM_GROUP2_OFFSET = 0x6000U, /**< 备份 2 起始偏移。 */
	NVM_RESERVED_OFFSET = 0x9000U, /**< NvM 占用结束边界，其上是未分配预留区。 */
	NVM_PARAM_SEC_SIZE_BYTES = 0x400U, /**< AB 状态单扇区 1 KB，等于 DFlash 擦除单位。 */
	NVM_PARAM_SEC_A_OFFSET = 0x1F800U, /**< AB 状态记录槽 A 起始偏移。 */
	NVM_PARAM_SEC_B_OFFSET = 0x1FC00U, /**< AB 状态记录槽 B 起始偏移。 */
	NVM_MIN_DFLASH_BYTES = 128U * 1024U, /**< 必须始终可用的低半区容量（EEE 使能时的全部可用空间）。 */
	NVM_SECTOR_FORMAT = 0x5BU /**< 扇区格式标记，用于识别已初始化的介质。 */
};

_Static_assert(FEE_SECTOR_NUM == 2U || FEE_SECTOR_NUM == 3U, "unsupported group count");

/* NvM 三份备份互不重叠，且不侵入预留区。 */
_Static_assert((NVM_GROUP0_OFFSET + NVM_GROUP_BYTES) <= NVM_GROUP1_OFFSET &&
               (NVM_GROUP1_OFFSET + NVM_GROUP_BYTES) <= NVM_GROUP2_OFFSET &&
               (NVM_GROUP2_OFFSET + NVM_GROUP_BYTES) <= NVM_RESERVED_OFFSET,
               "NvM backup groups overlap");

/* PARAM 不得压到 NvM：预留区至少留出一个扇区的空档。 */
_Static_assert((NVM_RESERVED_OFFSET + NVM_PARAM_SEC_SIZE_BYTES) <= NVM_PARAM_SEC_A_OFFSET,
               "PARAM sector A intrudes NvM reserved area");

/* 两槽必须紧邻，中间有缝就等于少一个扇区的余量。 */
_Static_assert((NVM_PARAM_SEC_A_OFFSET + NVM_PARAM_SEC_SIZE_BYTES) == NVM_PARAM_SEC_B_OFFSET,
               "PARAM sector B must directly follow sector A");

/* 不得越出低 128 KB：EEE 使能时 0x20000 以上不可编程。 */
_Static_assert((NVM_PARAM_SEC_B_OFFSET + NVM_PARAM_SEC_SIZE_BYTES) <= NVM_MIN_DFLASH_BYTES,
               "PARAM sectors exceed low 128KB window");

/* 两槽都要按 1 KB 对齐：DFlash 以扇区为擦除单位，未对齐的"扇区"会连带擦掉邻居。 */
_Static_assert(((NVM_PARAM_SEC_A_OFFSET % NVM_PARAM_SEC_SIZE_BYTES) == 0U) &&
               ((NVM_PARAM_SEC_B_OFFSET % NVM_PARAM_SEC_SIZE_BYTES) == 0U),
               "PARAM sector offset not 1KB aligned");
#define FEE_BLOCK_ODO_DATASET0        (0x10)  /**< 里程(8B) dataset0 */
#define FEE_BLOCK_ODO_DATASET1        (0x11)  /**< 里程 dataset1 */
#define FEE_BLOCK_ODO_DATASET2        (0x12)  /**< 里程 dataset2 */
#define FEE_BLOCK_STAT_DATASET0       (0x20)  /**< 车速/能耗统计(16B) dataset0 */
#define FEE_BLOCK_STAT_DATASET1       (0x21)  /**< 车速/能耗统计 dataset1 */
#define FEE_BLOCK_STAT_DATASET2       (0x22)  /**< 车速/能耗统计 dataset2 */
#define FEE_BLOCK_WINDOW_DATASET0     (0x30)  /**< 车窗学习值(32B) dataset0 */
#define FEE_BLOCK_WINDOW_DATASET1     (0x31)  /**< 车窗学习值 dataset1 */
#define FEE_BLOCK_WINDOW_DATASET2     (0x32)  /**< 车窗学习值 dataset2 */
#define FEE_BLOCK_TPMS_DATASET0       (0x40)  /**< TPMS 学习(16B) dataset0 */
#define FEE_BLOCK_TPMS_DATASET1       (0x41)  /**< TPMS 学习 dataset1 */
#define FEE_BLOCK_TPMS_DATASET2       (0x42)  /**< TPMS 学习 dataset2 */
#define FEE_BLOCK_IMMO_DATASET0       (0x50)  /**< IMMO/安全标志(16B) dataset0 */
#define FEE_BLOCK_IMMO_DATASET1       (0x51)  /**< IMMO/安全标志 dataset1 */
#define FEE_BLOCK_IMMO_DATASET2       (0x52)  /**< IMMO/安全标志 dataset2 */
#define FEE_BLOCK_EDR_DATASET0        (0x60)  /**< EDR 碰撞记录(128B) dataset0 */
#define FEE_BLOCK_EDR_DATASET1        (0x61)  /**< EDR 碰撞记录 dataset1 */
#define FEE_BLOCK_EDR_DATASET2        (0x62)  /**< EDR 碰撞记录 dataset2 */
#define FEE_BLOCK_LIGHT_DATASET0      (0x70)  /**< 灯光配置(16B) dataset0 */
#define FEE_BLOCK_LIGHT_DATASET1      (0x71)  /**< 灯光配置 dataset1 */
#define FEE_BLOCK_LIGHT_DATASET2      (0x72)  /**< 灯光配置 dataset2（第 3 副本） */
#define FEE_BLOCK_GLOBAL_DATASET0     (0x80)  /**< BCM 全局配置(16B) dataset0 */
#define FEE_BLOCK_GLOBAL_DATASET1     (0x81)  /**< BCM 全局配置 dataset1 */
#define FEE_BLOCK_GLOBAL_DATASET2     (0x82)  /**< BCM 全局配置 dataset2（第 3 副本） */
#define FEE_BLOCK_AC_DATASET0         (0x90)  /**< AC 记忆(8B) dataset0 */
#define FEE_BLOCK_AC_DATASET1         (0x91)  /**< AC 记忆 dataset1 */
#define FEE_BLOCK_AC_DATASET2         (0x92)  /**< AC 记忆 dataset2（第 3 副本） */
#define FEE_BLOCK_DTC_DATASET0        (0xa0)  /**< DTC 快照(256B) dataset0 */
#define FEE_BLOCK_DTC_DATASET1        (0xa1)  /**< DTC 快照 dataset1 */
#define FEE_BLOCK_DTC_DATASET2        (0xa2)  /**< DTC 快照 dataset2（第 3 副本） */
#define FEE_BLOCK_VIN_DATASET0        (0xb0)  /**< VIN(24B, 17 字符 8 对齐) */
#define FEE_BLOCK_VARIANT_DATASET0    (0xc0)  /**< 变种编码(8B) */
#define FEE_BLOCK_DID_DATASET0        (0xd0)  /**< 可写 DID 快照(128B) */

/**
 * @brief  将有效数据长度向上对齐到 NVM 物理存储边界。
 * @param  use_size_bytes 数据与 CRC 的有效长度，单位为字节。
 * @return 8 字节对齐后的物理存储长度，单位为字节。
 */
#define NVM_STORAGE_SIZE_BYTES(use_size_bytes) \
	(((use_size_bytes) + (NVM_STORAGE_ALIGNMENT_BYTES - 1U)) & \
	 ~(NVM_STORAGE_ALIGNMENT_BYTES - 1U))

/** @brief NVM 持久化布局的编译期尺寸常量。 */
typedef enum
{
	NVM_LAYOUT_VERSION = 2U, /**< 当前盘上布局版本；R03 尺寸收口后的首个显式版本。 */
	NVM_STORAGE_ALIGNMENT_BYTES = 8U, /**< DFlash 写入和 Fee 块的对齐字节数。 */
	NVM_CRC_SIZE_BYTES = 1U, /**< 当前所有持久化块使用的 CRC8 字节数。 */

	NVM_ODO_DATA_SIZE_BYTES = 8U, /**< 里程业务数据长度。 */
	NVM_STAT_DATA_SIZE_BYTES = 16U, /**< 统计业务数据长度。 */
	NVM_WINDOW_DATA_SIZE_BYTES = 32U, /**< 车窗学习业务数据长度。 */
	NVM_TPMS_DATA_SIZE_BYTES = 16U, /**< TPMS 学习业务数据长度。 */
	NVM_IMMO_DATA_SIZE_BYTES = 16U, /**< 防盗业务数据长度。 */
	NVM_EDR_DATA_SIZE_BYTES = 128U, /**< EDR 业务数据长度。 */
	NVM_LIGHT_DATA_SIZE_BYTES = 16U, /**< 灯光配置业务数据长度。 */
	NVM_GLOBAL_DATA_SIZE_BYTES = 16U, /**< BCM 全局配置业务数据长度。 */
	NVM_AC_DATA_SIZE_BYTES = 8U, /**< 空调记忆业务数据长度。 */
	NVM_DTC_DATA_SIZE_BYTES = 256U, /**< DTC 快照业务数据长度。 */
	NVM_VIN_DATA_SIZE_BYTES = 24U, /**< VIN 业务数据长度。 */
	NVM_VARIANT_DATA_SIZE_BYTES = 8U, /**< 变种编码业务数据长度。 */
	NVM_DID_DATA_SIZE_BYTES = 192U, /**< 可写 DID 打包快照长度（M2-02）。
	                                *   现用 127 B（6 条 NVM_RW DID + 每条 3 B 头），
	                                *   留 65 B 余量：再加 3 条小 DID 不必动块尺寸。
	                                *   ⚠ 用完时 `Uds_ExportDidSnapshot` 会返回 false，
	                                *   0x2E 回 0x72（**不会**写半截），不会静默丢数据。 */

	NVM_ODO_USE_SIZE_BYTES = NVM_ODO_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 里程数据与 CRC 的有效长度。 */
	NVM_STAT_USE_SIZE_BYTES = NVM_STAT_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 统计数据与 CRC 的有效长度。 */
	NVM_WINDOW_USE_SIZE_BYTES = NVM_WINDOW_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 车窗数据与 CRC 的有效长度。 */
	NVM_TPMS_USE_SIZE_BYTES = NVM_TPMS_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< TPMS 数据与 CRC 的有效长度。 */
	NVM_IMMO_USE_SIZE_BYTES = NVM_IMMO_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 防盗数据与 CRC 的有效长度。 */
	NVM_EDR_USE_SIZE_BYTES = NVM_EDR_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< EDR 数据与 CRC 的有效长度。 */
	NVM_LIGHT_USE_SIZE_BYTES = NVM_LIGHT_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 灯光数据与 CRC 的有效长度。 */
	NVM_GLOBAL_USE_SIZE_BYTES = NVM_GLOBAL_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 全局配置与 CRC 的有效长度。 */
	NVM_AC_USE_SIZE_BYTES = NVM_AC_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 空调数据与 CRC 的有效长度。 */
	NVM_DTC_USE_SIZE_BYTES = NVM_DTC_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< DTC 数据与 CRC 的有效长度。 */
	NVM_VIN_USE_SIZE_BYTES = NVM_VIN_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< VIN 数据与 CRC 的有效长度。 */
	NVM_VARIANT_USE_SIZE_BYTES = NVM_VARIANT_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< 变种数据与 CRC 的有效长度。 */
	NVM_DID_USE_SIZE_BYTES = NVM_DID_DATA_SIZE_BYTES + NVM_CRC_SIZE_BYTES, /**< DID 快照与 CRC 的有效长度。 */

	NVM_ODO_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_ODO_USE_SIZE_BYTES), /**< 里程物理存储长度。 */
	NVM_STAT_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_STAT_USE_SIZE_BYTES), /**< 统计物理存储长度。 */
	NVM_WINDOW_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_WINDOW_USE_SIZE_BYTES), /**< 车窗物理存储长度。 */
	NVM_TPMS_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_TPMS_USE_SIZE_BYTES), /**< TPMS 物理存储长度。 */
	NVM_IMMO_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_IMMO_USE_SIZE_BYTES), /**< 防盗物理存储长度。 */
	NVM_EDR_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_EDR_USE_SIZE_BYTES), /**< EDR 物理存储长度。 */
	NVM_LIGHT_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_LIGHT_USE_SIZE_BYTES), /**< 灯光配置物理存储长度。 */
	NVM_GLOBAL_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_GLOBAL_USE_SIZE_BYTES), /**< 全局配置物理存储长度。 */
	NVM_AC_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_AC_USE_SIZE_BYTES), /**< 空调记忆物理存储长度。 */
	NVM_DTC_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_DTC_USE_SIZE_BYTES), /**< DTC 快照物理存储长度。 */
	NVM_VIN_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_VIN_USE_SIZE_BYTES), /**< VIN 物理存储长度。 */
	NVM_VARIANT_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_VARIANT_USE_SIZE_BYTES), /**< 变种编码物理存储长度。 */
	NVM_DID_STORAGE_SIZE_BYTES = NVM_STORAGE_SIZE_BYTES(NVM_DID_USE_SIZE_BYTES), /**< DID 快照物理存储长度。 */

	NVM_MAX_STORAGE_SIZE_BYTES = NVM_DTC_STORAGE_SIZE_BYTES /**< 所有块中的最大物理存储长度。 */
} nvm_layout_size_t;

#endif /* NVM_LAYOUT_H */
