/**
 * @file hal_flash.h
 * @brief PFlash 擦写接口。调用方须校验整个擦除扇区的归属。
 * @author  binbina
 * @version V1.0.2
 * @ingroup  hal
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_FLASH_H
#define HAL_FLASH_H

#include <stdbool.h>
#include <stdint.h>

#include "hal_comm.h"   /* hal_status_t / HAL_OK / HAL_ERR_PFLASH_* */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief PFlash 扇区尺寸（字节）—— 平台事实：CVM014x `FLASHDRV_PFLASH_SECTOR_SIZE`
 * @note 接口层不 include SDK，故此处给出常量值；平台实现里由静态断言与 SDK 宏核对。
 */
#define HAL_FLASH_SECTOR_SIZE   (2048U)

/** @brief 编程粒度（字节）—— 平台事实：`FLASHDRV_PHRASE_SIZE`（含硬件 ECC 由控制器计算） */
#define HAL_FLASH_PHRASE_SIZE   (8U)

/**
 * @brief 初始化 PFlash 模块（幂等）
 * @retval HAL_OK 成功（或已初始化）
 * @retval HAL_ERR_HARDWARE 驱动寄存器/基址/容量回读校验不通过
 */
hal_status_t hal_flash_init(void);

/**
 * @brief 查询 PFlash 基址（只读，来自 SDK 配置回读）
 * @return 基址；未初始化时返回 0
 */
uint32_t hal_flash_base(void);

/**
 * @brief 查询 PFlash 容量（只读，来自 SDK 配置回读）
 * @return 字节数；未初始化时返回 0
 */
uint32_t hal_flash_size(void);

/**
 * @brief 判断 [addr, addr+size) 是否完全落在 PFlash 范围内
 * @param [in] addr 起始地址（允许任意对齐，内部按扇区展开）
 * @param [in] size 长度（0 视为合法，无实际动作）
 * @return true = 合法
 * @note 本函数不碰硬件，可在初始化前调用（供上层先判参数再动作）。
 * @warning 这是物理范围判断，不是安全策略判断 —— "这块区域能不能被这个调用方擦"属上层职责（boot 的规则见 `boot_uds.c`）。
 */
bool hal_flash_is_range_ok(uint32_t addr, uint32_t size);

/**
 * @brief 擦除 [addr, addr+size) 覆盖的全部 PFlash 扇区
 * @param [in] addr 起始地址（内部向下对齐到扇区）
 * @param [in] size 长度
 * @retval HAL_OK 成功（含"本来就是空扇区 ⇒ 跳过物理擦除"）
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_PARAM 范围越界
 * @retval HAL_ERR_PFLASH_ERASE 物理擦除失败，或擦后回读不为全 `0xFF`
 * @note 已空的扇区跳过物理擦除：省寿命、省时间（与 `hal_dflash_erase` 同策略）。
 */
hal_status_t hal_flash_erase_range(uint32_t addr, uint32_t size);

/**
 * @brief 编程 [addr, addr+len) 到 PFlash（内部按 8 字节 phrase 分解）
 * @param [in] addr 起始地址，必须 8 字节对齐
 * @param [in] data 待写数据
 * @param [in] len 长度（允许非 8 的倍数 —— 末 phrase 用 `0xFF` 补齐后编程， 与"镜像按 `0xFF` 填充"的落盘约定一致）
 * @retval HAL_OK 成功且整段回读校验一致
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_PARAM `data == NULL` 或范围越界
 * @retval HAL_ERR_PFLASH_ALIGN 地址未按 8 字节对齐
 * @retval HAL_ERR_PFLASH_VERIFY 回读与写入不一致
 */
hal_status_t hal_flash_program(uint32_t addr, const uint8_t *data, uint32_t len);

/**
 * @brief 读取 PFlash 数据（内存映射直读）
 * @param [in] addr 起始地址
 * @param [out] buf 输出缓冲
 * @param [in] len 长度
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM `buf == NULL` 或范围越界
 * @note 不做 ECC 双位错误上报（见 flash/readme.md）。
 */
hal_status_t hal_flash_read(uint32_t addr, uint8_t *buf, uint32_t len);

/**
 * @brief 判空：[addr, addr+len) 是否全为 `0xFF`
 * @param [in] addr 起始地址，必须 8 字节（phrase）对齐
 * @param [in] len 长度，必须 8 字节对齐
 * @param [out] blank 结果
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM `blank == NULL` 或范围越界
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_PFLASH_ALIGN 地址/长度未按 8 字节对齐
 */
hal_status_t hal_flash_is_blank(uint32_t addr, uint32_t len, bool *blank);

#ifdef __cplusplus
}
#endif

#endif /* HAL_FLASH_H */

/**
 * @}
 */ /* end of defgroup hal_flash */
