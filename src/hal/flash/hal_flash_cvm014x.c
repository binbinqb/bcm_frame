/**
 * @file    hal_flash_cvm014x.c
 * @brief   PFlash(程序 Flash)平台实现 —— CVM014x / SDK `FlashDrv`
 * @author  binbina
 * @version 1.1.1
 * @ingroup hal_flash
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.1.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_flash.h"

#include <stddef.h>
#include <string.h>

#include "drivers/flash/flash_drv.h"
#include "drivers/cpu/cva/CVM014x.h"   /* FTFC 等外设基址 token（flash_drv.h 不自带） */

/* 接口头的常量值必须与 SDK 事实一致 —— 不一致时**编译期**报错，不留给运行期 */
_Static_assert((unsigned)HAL_FLASH_SECTOR_SIZE == (unsigned)FLASHDRV_PFLASH_SECTOR_SIZE,
               "HAL_FLASH_SECTOR_SIZE does not match SDK FLASHDRV_PFLASH_SECTOR_SIZE");
_Static_assert((unsigned)HAL_FLASH_PHRASE_SIZE == (unsigned)FLASHDRV_PHRASE_SIZE,
               "HAL_FLASH_PHRASE_SIZE does not match SDK FLASHDRV_PHRASE_SIZE");

/* 私有状态 */

/** @brief SDK 驱动对象 */
static FlashDrvType s_drv;
/** @brief PFlash 基址（回读自 SDK 配置） */
static uint32_t     s_base;
/** @brief PFlash 容量（回读自 SDK 配置） */
static uint32_t     s_size;
/** @brief 已初始化（幂等标志） */
static bool         s_inited;

/* 内部辅助 */

/**
 * @brief 判断 [addr, addr+size) 是否完全落在 PFlash 范围内
 * @param [in] addr 起始地址
 * @param [in] size 长度（0 视为合法）
 * @return true = 合法
 * @note 用 64 位相加判溢出 —— `addr + size` 在 32 位下会回绕， 回绕后的"小值"会让越界检查恰好通过（地址校验最经典的漏洞）。
 */
static bool flash_range_ok(uint32_t addr, uint32_t size)
{
    if (size == 0U)
    {
        return true;
    }
    if (addr < s_base)
    {
        return false;
    }
    return ((uint64_t)addr + (uint64_t)size) <= ((uint64_t)s_base + (uint64_t)s_size);
}

/**
 * @brief 用控制器命令判 [addr, addr+len) 是否全为 0xFF
 * @param [in] addr 起始地址（须 8 字节对齐）
 * @param [in] len 长度（须 8 字节对齐且非 0）
 * @return @ref hal_status_t；`HAL_ERR_PFLASH_ERASE` = 存在非 1 的位（没擦干净）
 * @note `FlashDrv_Read1sSection` 要求整块落在同一个扇区内（SDK 自行校验， 跨扇区返回 ERROR）⇒ 本函数按扇区边界切块依次调用。
 */
static hal_status_t blank_check_by_ctrl(uint32_t addr, uint32_t len)
{
    uint32_t cur = addr;
    uint32_t end = addr + len;

    while (cur < end)
    {
        uint32_t left  = end - cur;
        uint32_t chunk = ((uint32_t)FLASHDRV_PFLASH_SECTOR_SIZE -
                          (cur % (uint32_t)FLASHDRV_PFLASH_SECTOR_SIZE));

        if (chunk > left)
        {
            chunk = left;
        }
        if (chunk == 0U)
        {
            break;
        }

        if (FlashDrv_Read1sSection(&s_drv, (uint32_t *)(uintptr_t)cur,
                                   chunk) != FLASHDRV_STATUS_SUCCESS)
        {
            return HAL_ERR_PFLASH_ERASE;
        }
        cur += chunk;
    }
    return HAL_OK;
}

/**
 * @brief 读一个字节（仅供 `hal_flash_read` 使用）
 * @param [in] addr 地址
 * @return 该地址的字节值
 * @note 用 `volatile` 约束 —— 否则编译器会把读优化成寄存器/常量。
 */
static uint8_t flash_byte(uint32_t addr)
{
    return *(const volatile uint8_t *)(uintptr_t)addr;
}

/* 公共 API 实现 */

hal_status_t hal_flash_init(void)
{
    FlashDrv_ConfigType cfg;

    if (s_inited)
    {
        return HAL_OK;              /* 幂等 */
    }

    /* 绑定 FTFC 寄存器基址 */
    FlashDrv_Init(&s_drv, FTFC);

    /* 仅 callback 可配置（SDK 注释明说其余字段 "should NOT be changed"） */
    FlashDrv_GetDefaultConfig(&cfg);
    cfg.callback = NULL;            /* 阻塞式，不需要 cmd-done 回调 */
    FlashDrv_Configure(&s_drv, &cfg);

    if ((s_drv.reg == NULL) || (s_drv.pflashsize == 0U))
    {
        return HAL_ERR_HARDWARE;
    }

    s_base   = s_drv.pflashbase;
    s_size   = s_drv.pflashsize;
    s_inited = true;
    return HAL_OK;
}

uint32_t hal_flash_base(void)
{
    return s_base;
}

uint32_t hal_flash_size(void)
{
    return s_size;
}

bool hal_flash_is_range_ok(uint32_t addr, uint32_t size)
{
    /* 纯算术判断（不碰硬件），供上层"先判参数再动作" */
    if (s_size == 0U)
    {
        return false;               /* 尚未 init ⇒ 还没有可信的 PFlash 描述 */
    }
    return flash_range_ok(addr, size);
}

hal_status_t hal_flash_erase_range(uint32_t addr, uint32_t size)
{
    uint32_t cur;
    uint32_t end;

    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }
    if (size == 0U)
    {
        return HAL_OK;              /* 空请求: 无动作 */
    }
    if (!flash_range_ok(addr, size))
    {
        return HAL_ERR_PARAM;
    }

    /* 起点向下对齐到扇区、终点向上覆盖 ⇒ 擦除"覆盖到的全部扇区" */
    cur = addr - (addr % HAL_FLASH_SECTOR_SIZE);
    end = addr + size;

    while (cur < end)
    {
        if (blank_check_by_ctrl(cur, HAL_FLASH_SECTOR_SIZE) != HAL_OK)
        {
            if (FlashDrv_EraseSector(&s_drv, (uint32_t *)(uintptr_t)cur,
                                     FLASHDRV_SCTERS_RETRY) != FLASHDRV_STATUS_SUCCESS)
            {
                return HAL_ERR_PFLASH_ERASE;
            }

            /* 擦后回读：不为全 0xFF 即判失败（"命令说成功" ≠ "物理上擦干净了"） */
            if (blank_check_by_ctrl(cur, HAL_FLASH_SECTOR_SIZE) != HAL_OK)
            {
                return HAL_ERR_PFLASH_ERASE;
            }
        }

        cur += HAL_FLASH_SECTOR_SIZE;
    }

    return HAL_OK;
}

hal_status_t hal_flash_program(uint32_t addr, const uint8_t *data, uint32_t len)
{
    uint8_t  phrase[HAL_FLASH_PHRASE_SIZE];
    uint32_t off = 0U;

    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }
    if ((data == NULL) || (!flash_range_ok(addr, len)))
    {
        return HAL_ERR_PARAM;
    }
    if ((addr % HAL_FLASH_PHRASE_SIZE) != 0U)
    {
        return HAL_ERR_PFLASH_ALIGN;
    }
    if (len == 0U)
    {
        return HAL_OK;
    }

    while (off < len)
    {
        uint32_t n = len - off;

        if (n > HAL_FLASH_PHRASE_SIZE)
        {
            n = HAL_FLASH_PHRASE_SIZE;
        }

        /* 末 phrase 不足 8 字节 ⇒ 用 0xFF 补齐（与"镜像按 0xFF 填充"的落盘约定一致） */
        (void)memset(&phrase[0], 0xFF, sizeof(phrase));
        (void)memcpy(&phrase[0], &data[off], (size_t)n);

        if (FlashDrv_ProgramPhrase(&s_drv, (uint32_t *)(uintptr_t)(addr + off),
                                   &phrase[0], true) != FLASHDRV_STATUS_SUCCESS)
        {
            return HAL_ERR_PFLASH_PROGRAM;      /* 命令本身失败（目标未擦除/受保护等）*/
        }

        /* 逐 phrase 用**控制器命令**校验（不用 CPU 回读，理由见文件头）。 */
        if (FlashDrv_CheckPhrase(&s_drv, (uint32_t *)(uintptr_t)(addr + off),
                                 &phrase[0]) != FLASHDRV_STATUS_SUCCESS)
        {
            return HAL_ERR_PFLASH_VERIFY;
        }

        off += HAL_FLASH_PHRASE_SIZE;   /* 按 phrase 步进（末块补 0xFF 后同样前进 8） */
    }

    return HAL_OK;
}

hal_status_t hal_flash_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    uint32_t i;

    if ((buf == NULL) || (!flash_range_ok(addr, len)))
    {
        return HAL_ERR_PARAM;
    }

    for (i = 0U; i < len; i++)
    {
        buf[i] = flash_byte(addr + i);
    }
    return HAL_OK;
}

hal_status_t hal_flash_is_blank(uint32_t addr, uint32_t len, bool *blank)
{
    hal_status_t st;

    if (blank == NULL)
    {
        return HAL_ERR_PARAM;
    }
    if (!s_inited)
    {
        return HAL_ERR_NOT_INIT;
    }
    if (!flash_range_ok(addr, len))
    {
        return HAL_ERR_PARAM;
    }
    /* 控制器命令要求两个参数都按 phrase（8 B）对齐 —— 明确拒绝，而不是静默降级成 CPU 回读 */
    if (((addr % HAL_FLASH_PHRASE_SIZE) != 0U) || ((len % HAL_FLASH_PHRASE_SIZE) != 0U))
    {
        return HAL_ERR_PFLASH_ALIGN;
    }
    if (len == 0U)
    {
        *blank = true;
        return HAL_OK;
    }

    st = blank_check_by_ctrl(addr, len);
    if (st == HAL_OK)
    {
        *blank = true;
        return HAL_OK;
    }
    if (st == HAL_ERR_PFLASH_ERASE)
    {
        *blank = false;
        return HAL_OK;
    }
    return st;
}
