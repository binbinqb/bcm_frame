/**
 * @file    crc32.h
 * @brief   统一 CRC-32 计算库（IEEE 802.3 / zlib 变体）——对外接口
 * @author  binbina
 * @version 1.0
 * @date    2026-09-10
 * @details 项目唯一 CRC-32 算法真源（src/kernel/Common），bootloader 与 app
 *          共用，禁止各模块私散实现。
 *
 *          算法参数（标准 check 数据 "123456789" -> 0xCBF43926）：
 *          - 多项式    poly   = 0x04C11DB7（反射形式 0xEDB88320）
 *          - 初值      init   = 0xFFFFFFFF
 *          - 结果异或  xorout = 0xFFFFFFFF
 *          - 输入/输出 反射（LSB-first，zlib/Python zlib.crc32 同款）
 *
 *          与 AN00325 官方 Bootloader 设计指南 §2.3.6 的 App 分区 CRC
 *          契约一致（官方"poly 0x04C11DB7、初值 0xFFFFFFFF、结果取反"
 *          的反射等价形式），boot A/B 分区校验、postbuild 填槽、
 *          host_flasher 均使用本变体。
 *
 *          提供两种使用形态：
 *          - 单次计算：@ref crc32_calc
 *          - 流式增量（数据分块到达，如 UDS 0x36 分块下载）：
 *            @ref crc32_init -> @ref crc32_update (可多次) -> @ref crc32_final
 *
 * @note    全部接口可重入、无静态内部状态；状态由调用方持有。
 * @warning 换算法参数即换契约：跨端（boot/app/上位机）比对 CRC 前
 *          必须确认使用同一变体。
 */
#ifndef CRC32_H
#define CRC32_H

#include <stdint.h>

/* ================================================================== */
/*                          对外接口                                   */
/* ================================================================== */

/**
 * @brief  流式计算初值
 * @return CRC-32 寄存器初值（0xFFFFFFFF）
 * @note   与 @ref crc32_update / @ref crc32_final 配套使用
 */
uint32_t crc32_init(void);

/**
 * @brief  流式增量计算
 * @param[in] crc  上一次的 CRC 寄存器值（首块用 @ref crc32_init）
 * @param[in] data 数据缓冲区（允许 NULL 仅当 len==0）
 * @param[in] len  字节数
 * @return 更新后的 CRC 寄存器值（中间态，非最终校验值）
 */
uint32_t crc32_update(uint32_t crc, const uint8_t *data, uint32_t len);

/**
 * @brief  流式计算收尾（终值异或）
 * @param[in] crc @ref crc32_update 输出的中间态
 * @return 最终 CRC-32 校验值
 */
uint32_t crc32_final(uint32_t crc);

/**
 * @brief  单次 CRC-32 计算（等价 init -> update -> final）
 * @param[in] data 数据缓冲区（允许 NULL 仅当 len==0）
 * @param[in] len  字节数
 * @return 最终 CRC-32 校验值
 * @code
 *      uint32_t crc = crc32_calc(buf, len);
 * @endcode
 */
uint32_t crc32_calc(const uint8_t *data, uint32_t len);

#endif /* CRC32_H */
