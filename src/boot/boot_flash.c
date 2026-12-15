/**
 * @file    boot_flash.c
 * @brief   PFlash 下载后端实现（惰性擦除 + 8 B 对齐累积 + 收尾自检）。
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2b 首版|
 */

#include "boot_flash.h"

#include "boot_image.h"
#include "boot_layout.h"
#include "boot_state.h"
#include "hal_flash.h"

#include <string.h>

/** @brief 每拍最多擦除的扇区数：2 × 2 KiB ≈ 40 ms，留足 P2 余量。 */
#define BOOT_FLASH_ERASE_PER_CALL   (2U)
/** @brief 整槽擦除每拍的扇区数：4 × 2 KiB ≈ 80 ms。 */
#define BOOT_FLASH_ERASE_ALL_STEP   (4U)
/** @brief 每 N 拍补一帧 0x78（约 0.6~1.3 s，必须小于 P2* = 2 s）。 */
#define BOOT_FLASH_RCRRP_EVERY      (16U)

/** @brief 单块可接受的最大长度（含 SID 与块序号 2 B），与 UDS_MAX_PAYLOAD_SIZE 对齐。 */
#define BOOT_FLASH_MAX_BLOCK        (1024U)

/** @brief 编程粒度。 */
#define BOOT_FLASH_PHRASE           (BOOTIF_PHRASE_SIZE)

/** @brief 后端状态。 */
typedef struct
{
    bool     active;          /**< 0x34 已受理。 */
    uint32_t base;            /**< 下载起始地址。 */
    uint32_t size;            /**< 下载总长度。 */
    uint32_t erased_to;       /**< 已擦除区上界（不含）；只增不减。 */
    uint32_t blk_addr;        /**< 当前块地址：变了说明换块。 */
    uint16_t blk_len;         /**< 当前块长度。 */
    uint32_t step;            /**< 分拍计数（决定何时补 0x78）。 */
    uint32_t wr_next;         /**< 下一个待编程字节地址（8 B 对齐）。 */
    uint8_t  acc[BOOT_FLASH_PHRASE]; /**< 不满一个 phrase 的尾巴。 */
    uint8_t  acc_len;         /**< 尾巴字节数。 */
    bool     erase_all;       /**< 整槽擦除进行中。 */
    uint32_t erase_addr;      /**< 整槽擦除的下一个扇区。 */
} boot_flash_ctx_t;

static boot_flash_ctx_t s_ctx;

/** @brief 槽基址。 */
static uint32_t slot_base_of(uint8_t slot)
{
    return (slot == 0U) ? BOOTIF_APP_A_BASE : BOOTIF_APP_B_BASE;
}

/** @brief 把地址向上对齐到扇区（返回开区间上界）。 */
static uint32_t sector_ceil(uint32_t addr)
{
    uint32_t rem = addr % BOOTIF_SECTOR_SIZE;
    return (rem == 0U) ? addr : (addr + (BOOTIF_SECTOR_SIZE - rem));
}

/** @brief 复位事务状态（不动 erase_all 以外的持久语义）。 */
static void ctx_reset(void)
{
    s_ctx.active = false;
    s_ctx.base = 0U;
    s_ctx.size = 0U;
    s_ctx.erased_to = 0U;
    s_ctx.blk_addr = 0U;
    s_ctx.blk_len = 0U;
    s_ctx.step = 0U;
    s_ctx.wr_next = 0U;
    s_ctx.acc_len = 0U;
}

/** @brief 冲掉尾巴（末尾用 0xFF 补齐，与"擦除态填充"约定一致）。 */
static bool flush_tail(void)
{
    while ((s_ctx.acc_len > 0U) && (s_ctx.acc_len < BOOT_FLASH_PHRASE))
    {
        s_ctx.acc[s_ctx.acc_len] = 0xFFU;
        s_ctx.acc_len++;
    }
    if (s_ctx.acc_len == 0U)
    {
        return true;
    }
    if (hal_flash_program(s_ctx.wr_next, s_ctx.acc, BOOT_FLASH_PHRASE) != HAL_OK)
    {
        return false;
    }
    s_ctx.wr_next += BOOT_FLASH_PHRASE;
    s_ctx.acc_len = 0U;
    return true;
}

/** @brief 把数据接到尾巴后面并逐 phrase 编程。 */
static bool program_stream(uint32_t addr, const uint8_t *data, uint16_t len)
{
    uint16_t i = 0U;

    /* 连续性判据要算上"上一块留下的半 phrase"：wr_next 指向该 phrase 的起点，
     * acc_len 是已填字节数，所以下一块的起点应是 wr_next + acc_len。
     * 只比 wr_next 会把每一块的第二块判成"乱序"（实测 36 块 2/129 即 0x72）。 */
    if ((addr != (s_ctx.wr_next + (uint32_t)s_ctx.acc_len)) ||
        (s_ctx.acc_len >= BOOT_FLASH_PHRASE))
    {
        return false;                      /* 地址不连续：调用方破坏了顺序假设 */
    }

    while (i < len)
    {
        uint8_t room = (uint8_t)(BOOT_FLASH_PHRASE - s_ctx.acc_len);
        uint16_t take = (uint16_t)((uint16_t)(len - i) < (uint16_t)room)
                            ? (uint16_t)(len - i) : (uint16_t)room;

        (void)memcpy(&s_ctx.acc[s_ctx.acc_len], &data[i], take);
        s_ctx.acc_len = (uint8_t)(s_ctx.acc_len + (uint8_t)take);
        i = (uint16_t)(i + take);

        if (s_ctx.acc_len == BOOT_FLASH_PHRASE)
        {
            if (hal_flash_program(s_ctx.wr_next, s_ctx.acc, BOOT_FLASH_PHRASE) != HAL_OK)
            {
                return false;
            }
            s_ctx.wr_next += BOOT_FLASH_PHRASE;
            s_ctx.acc_len = 0U;
        }
    }

    return true;
}

/* ================================================================
 * 后端四函数
 * ================================================================ */

static Uds_FlashResultType fb_begin(void *user, uint32_t addr, uint32_t size,
                                    uint16_t *max_block)
{
    uint32_t base = BootFlash_TargetBase();

    (void)user;

    if ((max_block == NULL) || (size == 0U))
    {
        return UDS_FLASH_FAIL;
    }
    /* 只接受"从槽基址开始、整段落在槽内"的下载：镜像必须从头写到尾，
     * 否则头部（向量表/镜像头）缺失，收尾自检必然失败，白擦一遍 Flash。 */
    if ((addr != base) || (size > BOOTIF_APP_SIZE))
    {
        return UDS_FLASH_FAIL;
    }

    ctx_reset();
    s_ctx.active = true;
    s_ctx.base = addr;
    s_ctx.size = size;
    s_ctx.erased_to = base;            /* 尚未擦除 */
    s_ctx.wr_next = addr;
    s_ctx.blk_addr = 0xFFFFFFFFUL;     /* 保证第一块被识别为"新块" */

    *max_block = (uint16_t)BOOT_FLASH_MAX_BLOCK;
    return UDS_FLASH_OK;
}

static Uds_FlashResultType fb_write(void *user, uint32_t addr, const uint8_t *data, uint16_t len)
{
    uint32_t need_end;

    (void)user;

    if (!s_ctx.active || (data == NULL) || (len == 0U))
    {
        return UDS_FLASH_FAIL;
    }
    if ((addr < s_ctx.base) || ((addr + len) > (s_ctx.base + s_ctx.size)))
    {
        return UDS_FLASH_FAIL;
    }

    /* 换块：重置分拍计数（同一块的重复调用必须保持同参幂等）。 */
    if ((addr != s_ctx.blk_addr) || (len != s_ctx.blk_len))
    {
        s_ctx.blk_addr = addr;
        s_ctx.blk_len = len;
        s_ctx.step = 0U;
    }

    /* 惰性擦除：把本块覆盖到的扇区补齐（每次有预算，跨拍继续）。 */
    need_end = sector_ceil(addr + len);
    if (need_end > (s_ctx.base + s_ctx.size))
    {
        need_end = sector_ceil(s_ctx.base + s_ctx.size);
    }
    while ((s_ctx.erased_to < need_end) && (s_ctx.erased_to < (s_ctx.base + BOOTIF_APP_SIZE)))
    {
        uint32_t budget = BOOT_FLASH_ERASE_PER_CALL;

        while ((budget > 0U) && (s_ctx.erased_to < need_end))
        {
            if (hal_flash_erase_range(s_ctx.erased_to, BOOTIF_SECTOR_SIZE) != HAL_OK)
            {
                ctx_reset();
                return UDS_FLASH_FAIL;
            }
            s_ctx.erased_to += BOOTIF_SECTOR_SIZE;
            budget--;
        }

        if (s_ctx.erased_to < need_end)
        {
            s_ctx.step++;
            return ((s_ctx.step % BOOT_FLASH_RCRRP_EVERY) == 0U) ? UDS_FLASH_RCRRP
                                                                 : UDS_FLASH_PENDING;
        }
    }

    /* 擦够了才写。program_stream 用 wr_next 检测顺序，乱序直接失败。 */
    if (!program_stream(addr, data, len))
    {
        ctx_reset();
        return UDS_FLASH_FAIL;
    }

    return UDS_FLASH_OK;
}

static Uds_FlashResultType fb_finish(void *user, uint32_t addr, uint32_t size)
{
    boot_image_info_t info;

    (void)user;

    if (!s_ctx.active)
    {
        return UDS_FLASH_FAIL;
    }
    (void)addr;
    (void)size;

    if (!flush_tail())
    {
        ctx_reset();
        return UDS_FLASH_FAIL;
    }

    /* 收尾自检：头 + 全量 CRC。**失败不提交**，由 31 FF03 决定是否登记 PENDING。 */
    if (!boot_image_check(s_ctx.base, 0U, &info))
    {
        ctx_reset();
        return UDS_FLASH_FAIL;
    }

    ctx_reset();
    return UDS_FLASH_OK;
}

static void fb_abort(void *user)
{
    (void)user;
    s_ctx.erase_all = false;
    ctx_reset();
}

static const uds_flash_t s_port = {
    .user = NULL,
    .begin = fb_begin,
    .write = fb_write,
    .finish = fb_finish,
    .abort = fb_abort
};

const uds_flash_t *BootFlash_Port(void)
{
    return &s_port;
}

uint32_t BootFlash_TargetBase(void)
{
    return slot_base_of(BootState_Target());
}

Uds_FlashResultType BootFlash_EraseSlotStep(void)
{
    uint32_t base = BootFlash_TargetBase();
    uint32_t budget = BOOT_FLASH_ERASE_ALL_STEP;

    if (!s_ctx.erase_all)
    {
        s_ctx.erase_all = true;
        s_ctx.erase_addr = base;
        s_ctx.step = 0U;
        ctx_reset();
    }

    while ((budget > 0U) && (s_ctx.erase_addr < (base + BOOTIF_APP_SIZE)))
    {
        if (hal_flash_erase_range(s_ctx.erase_addr, BOOTIF_SECTOR_SIZE) != HAL_OK)
        {
            s_ctx.erase_all = false;
            s_ctx.step = 0U;
            return UDS_FLASH_FAIL;
        }
        s_ctx.erase_addr += BOOTIF_SECTOR_SIZE;
        budget--;
    }

    if (s_ctx.erase_addr < (base + BOOTIF_APP_SIZE))
    {
        s_ctx.step++;
        return ((s_ctx.step % BOOT_FLASH_RCRRP_EVERY) == 0U) ? UDS_FLASH_RCRRP
                                                             : UDS_FLASH_PENDING;
    }

    s_ctx.erase_all = false;
    s_ctx.step = 0U;
    /* 整槽已空：把惰性擦除的水位直接拉到槽尾，后续 0x36 不再重复擦。 */
    s_ctx.erased_to = base + BOOTIF_APP_SIZE;
    return UDS_FLASH_OK;
}
