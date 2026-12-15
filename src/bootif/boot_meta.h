/**
 * @file    boot_meta.h
 * @brief   Boot Meta：A/B 镜像生命周期的持久化记账（56 B 双副本，落 DFlash）。
 * @details Meta 是**可变生命周期**的唯一载体：每槽 EMPTY/PENDING/CONFIRMED/BAD
 *          四态 + 试运行次数 attempts。镜像的"说明书"（长度、预期 CRC、版本）
 *          在 32 B 镜像头里，Meta 只缓存最近一次验证结果——镜像头是格式真源，
 *          Meta 是状态真源，两者谁也不能替代谁。
 *
 *          **双副本轮换提交**（见 .c 文件 §4.3 的硬规则）：
 *          - 读侧取"CRC 通过且 seq 最大"的副本；seq 相同取副本 0（确定性）；
 *          - 写侧只碰"非权威副本"，权威副本在提交全程保持有效，
 *            因此**任何时点至少有一份可用**（掉电矩阵见设计定案 §4.4）。
 *          - 两份都无效时允许"创建 seq=0 的新记录"（产线首次写入 /
 *            Factory Mode 收养），其余场景一律视为无 Meta。
 *
 *          **地址无关**：本模块不知道 DFlash 在哪。两个副本的地址与 Flash
 *          原语由调用方通过 @ref boot_meta_io_t 注入——Boot 传 hal_flash 的
 *          薄封装，主机测试传模拟器。任何一侧写死地址都会破坏这一契约。
 *
 * @note    记录 56 B = 7 个编程 phrase（8 B），一次 program 调用写完，
 *          不存在"半 phrase"的中间态。
 * @warning 擦写失败的返回值**必须被消费**：commit 返回 false 时调用方不得
 *          假装成功（设计定案 §4.5：attempts 写失败 ⇒ 禁止启动该 PENDING）。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P0 首版：双副本轮换加载/提交 + 四态状态操作|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOT_BOOT_META_H
#define BCM_BOOT_BOOT_META_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ================================================================
 * 1 常量
 * ================================================================ */

/** @brief Meta 记录魔数，"BMET"。 */
#define BOOT_META_MAGIC            (0x54454D42UL)
/** @brief 记录格式版本。加字段必须 +1，读侧靠它识别旧记录。 */
#define BOOT_META_FORMAT_VERSION   (1U)
/** @brief 记录总长：56 B，正好 7 个 8 B 编程 phrase。 */
#define BOOT_META_RECORD_SIZE      (56U)
/** @brief CRC 覆盖长度：除末尾 crc 字段外的全部 52 B。 */
#define BOOT_META_CRC_SPAN         (52U)
/** @brief 槽数量：A/B。 */
#define BOOT_META_SLOT_COUNT       (2U)

/* ================================================================
 * 2 类型
 * ================================================================ */

/**
 * @brief 单槽生命周期状态（存进 Meta 的 state 字节）。
 */
typedef enum
{
    BOOT_META_STATE_EMPTY     = 0U,  /**< 槽内无有效镜像（擦除后自然处于此态）。 */
    BOOT_META_STATE_PENDING   = 1U,  /**< 传输与检查通过、尚未被运行验证。 */
    BOOT_META_STATE_CONFIRMED = 2U,  /**< 跑过自检并主动确认。 */
    BOOT_META_STATE_BAD       = 3U   /**< 试运行次数用尽，或启动前校验失败。 */
} boot_meta_state_t;

/** @brief 单槽记账块（16 B，含 2 B 对齐填充）。 */
typedef struct
{
    uint8_t  state;      /**< @ref boot_meta_state_t 取值。 */
    uint8_t  attempts;   /**< 已消耗的试运行次数；App 确认时清零。 */
    uint8_t  version[3]; /**< major.minor.patch，仅供诊断与 preferred 兜底。 */
    uint8_t  reserved0;  /**< 对齐填充，编程时随 phrase 一起写入。 */
    uint32_t image_len;  /**< 已验证镜像长度的缓存，必须与镜像头一致。 */
    uint32_t image_crc;  /**< 已验证预期 CRC 的缓存，必须与镜像头一致。 */
} boot_meta_slot_t;

/** @brief Meta 记录（56 B，CRC 覆盖前 52 B）。 */
typedef struct
{
    uint32_t magic;                /**< @ref BOOT_META_MAGIC。 */
    uint16_t format_version;       /**< @ref BOOT_META_FORMAT_VERSION。 */
    uint16_t size;                 /**< sizeof(boot_meta_t)，与 format_version 互校。 */
    uint32_t seq;                  /**< 每次成功提交 +1；读侧取最大。 */
    uint32_t min_security_counter; /**< 防降级安全计数下限（镜像头校验用）。 */
    boot_meta_slot_t slot[2];      /**< 槽 0 = APP_A，槽 1 = APP_B。 */
    uint8_t  preferred;            /**< 提示：下次该启动哪个槽（0/1）；只是提示不是权威。 */
    uint8_t  reserved1[3];         /**< 对齐填充。 */
    uint32_t crc;                  /**< 覆盖本结构前 52 B（CRC-32/ISO-HDLC）。 */
} boot_meta_t;

/**
 * @brief Flash 接缝：地址与擦写原语由调用方注入。
 * @note  板端实现是对 hal_flash 的纯转发；主机测试注入模拟器。
 *        三个原语都返回 false 表示"这次操作没完成"——**对模拟掉电而言，
 *        返回 false 与掉电等价**，调用方必须按持久化失败处理。
 */
typedef struct
{
    /** @brief 读：从 addr 读 len 字节到 dst，成功返回 true。 */
    bool (*read)(uint32_t addr, void *dst, uint32_t len);
    /** @brief 擦：把 addr 起的整扇区恢复为擦除态（0xFF），成功返回 true。 */
    bool (*erase)(uint32_t addr);
    /** @brief 编程：把 len 字节写到 addr；len 必须是 8（phrase）的整数倍。 */
    bool (*program)(uint32_t addr, const uint8_t *src, uint32_t len);
    /** @brief Meta 副本 0 的绝对地址（DFlash 0x1F800，由配置传入）。 */
    uint32_t copy_addr[2];
} boot_meta_io_t;

/* 记录的物理布局必须钉死：phrase 对齐由 56 B 总长保证，
 * 字段错位的表现是"两颗编译器算出两个 CRC"，所以偏移也要断言。
 * 注：offsetof 在 MSVC C 模式不是整型常量表达式（IAR/GCC 是），
 * 后两条只在目标工具链下参与编译期验证；主机侧由 test_boot_meta.py
 * 运行时复核同样三条。 */
_Static_assert(sizeof(boot_meta_t) == BOOT_META_RECORD_SIZE, "meta size != 56");
_Static_assert(sizeof(boot_meta_slot_t) == 16U, "meta slot size != 16");
#if defined(__ICCARM__) || defined(__GNUC__)
_Static_assert(offsetof(boot_meta_t, slot[0]) == 16U, "slot[0] offset != 16");
_Static_assert(offsetof(boot_meta_t, slot[1]) == 32U, "slot[1] offset != 32");
_Static_assert(offsetof(boot_meta_t, crc) == BOOT_META_CRC_SPAN, "crc offset != 52");
#endif

/* ================================================================
 * 3 对外接口
 * ================================================================ */

/**
 * @brief  从双副本中加载当前 Meta。
 * @param[out] out 读到的记录（仅当返回 true 时有效）。
 * @param[in]  io  Flash 接缝。
 * @return true 两副本中至少一份有效；false 双副本都无效（等价于无 Meta）。
 * @note   判据：magic / format_version / size / state 合法 / CRC 全过，
 *         取 seq 最大者；seq 相同取副本 0。**任何一条不过整份作废**，
 *         不允许"部分接受"。
 */
bool boot_meta_load(boot_meta_t *out, const boot_meta_io_t *io);

/**
 * @brief  轮换提交一份新记录（seq 自动 +1）。
 * @param[in]  in  要提交的内容（seq 字段被忽略，提交时自动 +1）。
 * @param[out] out 实际写入的记录（含新 seq 与 CRC）；允许与 in 同一块内存。
 * @param[in]  io  Flash 接缝。
 * @return true 提交完成且回读比对通过；false 任一步失败，**持久化状态未知**，
 *         调用方必须按失败处理（重读 @ref boot_meta_load 恢复真相）。
 * @note   只碰非权威副本；两副本都无效时写入副本 0（seq=0 起步）。
 * @warning 调用前必须先改好 in 的业务字段；本函数不改业务字段。
 */
bool boot_meta_commit(const boot_meta_t *in, boot_meta_t *out, const boot_meta_io_t *io);

/**
 * @brief  置某槽状态并提交（confirm / mark bad / 重新登记 PENDING 都走这里）。
 * @param[in]  cur      当前记录（一般来自 @ref boot_meta_load）。
 * @param[in]  slot     槽号，0 或 1。
 * @param[in]  state    目标状态。
 * @param[in]  image_len 该槽已验证镜像长度缓存（与镜像头核对后写入）。
 * @param[in]  image_crc 该槽已验证预期 CRC 缓存。
 * @param[in]  io       Flash 接缝。
 * @param[out] out      提交后的新记录；允许与 cur 同一块内存。
 * @return true 提交成功；false 参数非法或持久化失败。
 * @note   置 CONFIRMED 时 attempts 自动清零（"确认即清账"）；其余状态不动 attempts。
 */
bool boot_meta_set_slot_state(const boot_meta_t *cur, uint8_t slot,
                              boot_meta_state_t state,
                              uint32_t image_len, uint32_t image_crc,
                              const boot_meta_io_t *io, boot_meta_t *out);

/**
 * @brief  试运行预算记账：PENDING 槽 attempts += 1 并持久化。
 * @param[in]  cur 当前记录。
 * @param[in]  slot 要记账的槽号（必须是 PENDING 态）。
 * @param[in]  io   Flash 接缝。
 * @param[out] out  提交后的新记录；允许与 cur 同一块内存。
 * @return true 记账成功；false 槽号非法 / 槽不是 PENDING / 持久化失败。
 * @note   返回 false 时调用方**必须放弃启动该 PENDING 槽**（定案 §4.5 第一行）：
 *         预算没有落盘就开跑，等于预算可以无限续期，回退机制失效。
 */
bool boot_meta_bump_attempts(const boot_meta_t *cur, uint8_t slot,
                             const boot_meta_io_t *io, boot_meta_t *out);

/**
 * @brief  更新 preferred 提示并提交。
 * @param[in]  cur  当前记录。
 * @param[in]  slot 期望下次优先启动的槽号（0/1）；其余值视为清除提示（0xFF）。
 * @param[in]  io   Flash 接缝。
 * @param[out] out  提交后的新记录；允许与 cur 同一块内存。
 * @return true 提交成功；false 持久化失败（preferred 只是提示，失败可忽略）。
 */
bool boot_meta_set_preferred(const boot_meta_t *cur, uint8_t slot,
                             const boot_meta_io_t *io, boot_meta_t *out);

#endif /* BCM_BOOT_BOOT_META_H */
