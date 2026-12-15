/**
 * @file hal_dflash.h
 * @brief DFlash 读、擦、写与判空。调用方串行管理 Flash 控制器。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_DFLASH_H
#define HAL_DFLASH_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 DFlash 模块(幂等)
 * @return HAL_OK 初始化成功(含重复初始化)
 * @return HAL_ERR_HARDWARE 配置/回读校验失败
 */
hal_status_t hal_dflash_init(void);

/**
 * @brief 擦除一个 DFlash 扇区(1KB)
 * @details 内部先判空: 目标扇区已全 0xFF 则跳过物理擦除直接返回(省寿命、省时); 否则擦除(带重试类型)后回读校验全 0xFF。
 * @param [in] addr 扇区内任意地址, 必须 1KB 扇区对齐且落在 DFlash 范围内
 * @return HAL_OK 擦除成功(或本来就已擦除)
 * @return HAL_ERR_NOT_INIT 模块未初始化
 * @return HAL_ERR_PARAM 地址越界
 * @return HAL_ERR_DFLASH_ALIGN 地址未 1KB 对齐
 * @return HAL_ERR_DFLASH_ERASE 擦除执行失败或擦后回读非空
 */
hal_status_t hal_dflash_erase(uint32_t addr);

/**
 * @brief 编程数据到 DFlash(按 8 字节 phrase 分解)
 * @param [in] addr 起始地址, 必须 8 字节对齐且落在 DFlash 范围内
 * @param [in] data 待写数据, 不允许 NULL
 * @param [in] len 长度(字节), 必须 8 的倍数; 0 视为无操作返回 HAL_OK
 * @return HAL_OK 全部 phrase 编程并校验成功
 * @return HAL_ERR_NOT_INIT 模块未初始化
 * @return HAL_ERR_PARAM data 为 NULL 或地址越界
 * @return HAL_ERR_DFLASH_ALIGN 地址未 8 对齐或长度非 8 倍数
 * @return HAL_ERR_DFLASH_ERASE 目标 phrase 未擦除
 * @return HAL_ERR_HARDWARE 编程指令执行失败
 * @return HAL_ERR_DFLASH_VERIFY 回读校验不一致
 * @pre 目标区域必须已擦除(全 0xFF)
 */
hal_status_t hal_dflash_program(uint32_t addr, const uint8_t *data, uint32_t len);

/**
 * @brief 读取 DFlash 数据(先查 ECC 再搬运)
 * @param [in] addr 起始地址, 须落在 DFlash 范围内
 * @param [out] buf 读出缓冲, 不允许 NULL
 * @param [in] len 长度(字节); 0 视为无操作返回 HAL_OK
 * @return HAL_OK 读取成功
 * @return HAL_ERR_NOT_INIT 模块未初始化
 * @return HAL_ERR_PARAM buf 为 NULL 或范围越界
 * @return HAL_ERR_DFLASH_VERIFY 任一覆盖 phrase 的 ECC 校验失效
 */
hal_status_t hal_dflash_read(uint32_t addr, uint8_t *buf, uint32_t len);

/**
 * @brief 判断区域是否为空(全 0xFF)
 * @param [in] addr 起始地址, 必须 8 字节对齐(SDK Read1sSection 要求)
 * @param [in] len 长度(字节), 必须 8 的倍数
 * @param [out] blank 判定结果: true=全空; 判定失败时不修改
 * @return HAL_OK 判定完成(结果看 *blank)
 * @return HAL_ERR_NOT_INIT 模块未初始化
 * @return HAL_ERR_PARAM blank 为 NULL 或范围越界
 * @return HAL_ERR_DFLASH_ALIGN 地址/长度未 8 对齐
 */
hal_status_t hal_dflash_verify_blank(uint32_t addr, uint32_t len, bool *blank);

/**
 * @brief 查询 DFlash 基址(只读)
 * @return 基址(CVM014x 为 0x10000000); 未初始化时返回 0
 */
uint32_t hal_dflash_base(void);

/**
 * @brief 查询 DFlash 总容量(只读)
 * @return 容量(字节, CVM014x 为 128KB); 未初始化时返回 0
 */
uint32_t hal_dflash_size(void);

/**
 * @brief 查询 EEE 分区是否有效(只读)
 * @return EEE 分区是否有效; 未初始化时返回 false
 */
bool hal_dflash_is_eee(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_DFLASH_H */
