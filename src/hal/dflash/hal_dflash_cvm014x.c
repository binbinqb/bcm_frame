/**
 * @version V1.0.1
 * @file    hal_dflash_cvm014x.c
 * @brief   CVM014x DFlash 平台实现(适配层)
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include <stddef.h>
#include <string.h>

#include "hal_dflash.h"

/* SDK 头 —— 本模块唯一 include SDK 的位置 */
#include "drivers/flash/flash_drv.h"
#include "drivers/cpu/cva/CVM014x.h"
#include "CVM014x_features.h"   /**< FEATURE_DFLASH_SIZE 等容量宏(flash_drv.h 不自带, SDK 源文件也是单独引) */

/* 私有状态 */

/**
 * SDK Flash 驱动实例(单实例, 无多路)
 */
static FlashDrvType s_drv;

/**
 * 模块初始化完成标志
 */
static bool s_inited = false;

/**
 * init 回读得到的 DFlash 基址(字节)
 */
static uint32_t s_base = 0U;

/**
 * init 回读得到的 DFlash 容量(字节)
 */
static uint32_t s_size = 0U;

static bool s_eeevld = false;

/* 内部辅助 */

/**
 * @brief 判断 [addr, addr+len) 是否完整落在 DFlash 范围内
 * @param addr 起始地址
 * @param len 长度(字节)
 * @return true 范围合法; false 越界或未初始化
 */
static bool range_ok(uint32_t addr, uint32_t len)
{
    if ((!s_inited) || (s_size == 0U)) {
        return false;
    }
    if (addr < s_base) {
        return false;
    }
    if (addr >= (s_base + s_size)) {
        return false;
    }
    /* 到此必有 s_base <= addr < 末尾, 无下溢风险 */
    return (len <= ((s_base + s_size) - addr));
}

/**
 * @brief SDK 状态码 → HAL 统一状态码
 * @param st SDK FlashDrv_Status 返回值
 * @return 对应的 hal_status_t
 */
static hal_status_t flash_to_hal(FlashDrv_Status st)
{
    hal_status_t ret;

    switch (st) {
    case FLASHDRV_STATUS_SUCCESS:
        ret = HAL_OK;
        break;

    case FLASHDRV_STATUS_BUSY:
        ret = HAL_ERR_BUSY;
        break;

    case FLASHDRV_STATUS_TIMEOUT:
        ret = HAL_ERR_TIMEOUT;
        break;

    /* ERROR/UNSUPPORTED/WARNING 及未知值: 统一归硬件错误, */
    default:
        ret = HAL_ERR_HARDWARE;
        break;
    }
    return ret;
}

/* 公共 API 实现 */

hal_status_t hal_dflash_init(void)
{
    FlashDrv_ConfigType cfg;
    uint32_t            expect_base;
    uint32_t            size_no_eee;

    if (s_inited) {
        return HAL_OK;   /* 幂等 */
    }

    /* 绑定 FTFC 寄存器基址(Init 内部按 FstatEeeVld 分支计算 base/size) */
    FlashDrv_Init(&s_drv, FTFC);

    /* 仅 callback 可配置(SDK 注释明说其余字段 "should NOT be changed") */
    FlashDrv_GetDefaultConfig(&cfg);
    cfg.callback = NULL;   /* 阻塞式, 暂不需要 cmd-done 回调 */
    FlashDrv_Configure(&s_drv, &cfg);

    expect_base = 0x10020000UL - FEATURE_DFLASH_SIZE;
    size_no_eee = FEATURE_DFLASH_SIZE + 0x20000UL;

    if ((s_drv.reg == NULL) ||
        (s_drv.dflashbase != expect_base) ||
        ((s_drv.dflashsize != FEATURE_DFLASH_SIZE) &&
         (s_drv.dflashsize != size_no_eee))) {
        return HAL_ERR_HARDWARE;
    }

    s_base   = s_drv.dflashbase;
    s_size   = s_drv.dflashsize;
    s_eeevld = s_drv.eeevld;
    s_inited = true;
    return HAL_OK;
}

hal_status_t hal_dflash_erase(uint32_t addr)
{
    FlashDrv_Status st;
    hal_status_t    ret;

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if ((addr & (FLASHDRV_DFLASH_SECTOR_SIZE - 1U)) != 0U) {
        return HAL_ERR_DFLASH_ALIGN;
    }
    if (!range_ok(addr, FLASHDRV_DFLASH_SECTOR_SIZE)) {
        return HAL_ERR_PARAM;
    }

    /* 判空: 已全 0xFF 的扇区跳过物理擦除 —— 省寿命、省时 */
    st = FlashDrv_Read1sSection(&s_drv, (uint32_t *)(uintptr_t)addr,
                                FLASHDRV_DFLASH_SECTOR_SIZE);
    if (st == FLASHDRV_STATUS_SUCCESS) {
        return HAL_OK;
    }

    /* 物理擦除(带重试类型, 与 demo fee_internal 一致) + 擦后回读校验 */
    st = FlashDrv_EraseSector(&s_drv, (uint32_t *)(uintptr_t)addr,
                              FLASHDRV_SCTERS_RETRY);
    if (st != FLASHDRV_STATUS_SUCCESS) {
        return HAL_ERR_DFLASH_ERASE;
    }

    st = FlashDrv_Read1sSection(&s_drv, (uint32_t *)(uintptr_t)addr,
                                FLASHDRV_DFLASH_SECTOR_SIZE);
    ret = (st == FLASHDRV_STATUS_SUCCESS) ? HAL_OK : HAL_ERR_DFLASH_ERASE;
    return ret;
}

hal_status_t hal_dflash_program(uint32_t addr, const uint8_t *data, uint32_t len)
{
    uint32_t     ofs;
    hal_status_t ret = HAL_OK;

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (data == NULL) {
        return HAL_ERR_PARAM;
    }
    if (len == 0U) {
        return HAL_OK;   /* 无操作 */
    }
    if (((addr & (FLASHDRV_PHRASE_SIZE - 1U)) != 0U) ||
        ((len % FLASHDRV_PHRASE_SIZE) != 0U)) {
        return HAL_ERR_DFLASH_ALIGN;
    }
    if (!range_ok(addr, len)) {
        return HAL_ERR_PARAM;
    }

    /* 逐 phrase: 判空 → 编程 → 回读校验(与 demo fee_internal 时序一致) */
    for (ofs = 0U; (ofs < len) && (ret == HAL_OK); ofs += FLASHDRV_PHRASE_SIZE) {
        uint32_t     paddr = addr + ofs;
        const uint8_t *pdata = &data[ofs];
        FlashDrv_Status st;

        /* 1) 目标 phrase 必须已擦除(SDK 约束: 不可在已编程 phrase 上再编程) */
        st = FlashDrv_Read1sSection(&s_drv, (uint32_t *)(uintptr_t)paddr,
                                    FLASHDRV_PHRASE_SIZE);
        if (st != FLASHDRV_STATUS_SUCCESS) {
            ret = HAL_ERR_DFLASH_ERASE;
            break;
        }

        /* 2) 编程 8 字节, ECC 字节由硬件生成(hweccen=true) */
        st = FlashDrv_ProgramPhrase(&s_drv, (uint32_t *)(uintptr_t)paddr,
                                    (uint8_t *)(uintptr_t)pdata, true);
        if (st != FLASHDRV_STATUS_SUCCESS) {
            ret = flash_to_hal(st);
            break;
        }

        /* 3) 回读校验: 编程值必须与期望一致 */
        st = FlashDrv_CheckPhrase(&s_drv, (uint32_t *)(uintptr_t)paddr,
                                  (uint8_t *)(uintptr_t)pdata);
        if (st != FLASHDRV_STATUS_SUCCESS) {
            ret = HAL_ERR_DFLASH_VERIFY;
            break;
        }
    }
    return ret;
}

hal_status_t hal_dflash_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    uint32_t chk_start;
    uint32_t chk_end;
    uint32_t p;

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (buf == NULL) {
        return HAL_ERR_PARAM;
    }
    if (len == 0U) {
        return HAL_OK;   /* 无操作 */
    }
    if (!range_ok(addr, len)) {
        return HAL_ERR_PARAM;
    }

    /* ECC 预检: 覆盖 [addr, addr+len) 的每个 8B phrase 先查 ECC 失效, */
    chk_start = addr & ~(FLASHDRV_PHRASE_SIZE - 1U);
    chk_end   = (addr + len + FLASHDRV_PHRASE_SIZE - 1U) &
                ~(FLASHDRV_PHRASE_SIZE - 1U);
    for (p = chk_start; p < chk_end; p += FLASHDRV_PHRASE_SIZE) {
        if (FlashDrv_CheckEccState(&s_drv, (uint32_t *)(uintptr_t)p) !=
            FLASHDRV_STATUS_SUCCESS) {
            return HAL_ERR_DFLASH_VERIFY;
        }
    }

    /* ECC 全通过, 按内存映射直接拷贝 */
    (void)memcpy(buf, (const void *)(uintptr_t)addr, len);
    return HAL_OK;
}

hal_status_t hal_dflash_verify_blank(uint32_t addr, uint32_t len, bool *blank)
{
    FlashDrv_Status st;

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (blank == NULL) {
        return HAL_ERR_PARAM;
    }
    if (((addr & (FLASHDRV_PHRASE_SIZE - 1U)) != 0U) ||
        ((len % FLASHDRV_PHRASE_SIZE) != 0U)) {
        return HAL_ERR_DFLASH_ALIGN;
    }
    if (!range_ok(addr, len)) {
        return HAL_ERR_PARAM;
    }

    /* 硬件判空: SUCCESS=全 0xFF, 其余(未判 1s)视为非空 —— 与 demo */
    st = FlashDrv_Read1sSection(&s_drv, (uint32_t *)(uintptr_t)addr, len);
    *blank = (st == FLASHDRV_STATUS_SUCCESS);
    return HAL_OK;
}

uint32_t hal_dflash_base(void)
{
    return s_base;
}

uint32_t hal_dflash_size(void)
{
    return s_size;
}

bool hal_dflash_is_eee(void)
{
    return s_eeevld;
}
