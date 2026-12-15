/**
 * @version V1.0.1
 * @file hal_dio.h
 * @brief 已配置 MCU 数字引脚的物理电平访问。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_DIO_H
#define HAL_DIO_H

#include "hal_comm.h"
#include "hal_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 借用 Port 的只读引脚句柄；不建立另一份引脚注册或运行状态。 */
typedef HalPort_HandleType HalDio_HandleType;

/**
 * @brief 读取数字输入或普通数字输出的引脚采样电平。
 * @param [in] pin 本注册表中已初始化的数字输入/输出；模拟与复用模式不支持。
 * @param [out] level 不得为 NULL；成功返回物理高低电平，失败保持原值。
 * @return HAL_OK、HAL_ERR_PARAM、HAL_ERR_NOT_INIT、HAL_ERR_NOT_SUPPORTED 或 HAL_ERR_HARDWARE。输出读数来自输入采样，不表示输出锁存器或负载反馈。
 * @note 初始化完成后可在任务/ISR 调用；平台访问有界且不阻塞。
 */
hal_status_t hal_dio_read(HalDio_HandleType pin, bool *level);

/**
 * @brief 写普通数字输出的物理电平。
 * @param [in] pin 本注册表中已初始化的数字输出；其他模式拒绝写入。
 * @param [in] level true 为高，false 为低；开漏高电平表示释放驱动。
 * @return HAL_OK、HAL_ERR_PARAM、HAL_ERR_NOT_INIT 或 HAL_ERR_NOT_SUPPORTED。
 * @note 成功表示提交寄存器动作，不保证外部负载已动作；调用上下文与 read 相同。
 */
hal_status_t hal_dio_write(HalDio_HandleType pin, bool level);

/**
 * @brief 使用硬件翻转寄存器切换普通数字输出锁存值。
 * @param [in] pin 本注册表中已初始化的数字输出；其他模式拒绝操作。
 * @return HAL_OK、HAL_ERR_PARAM、HAL_ERR_NOT_INIT 或 HAL_ERR_NOT_SUPPORTED。
 * @note 不读取引脚反馈来计算翻转；调用上下文与 read 相同。
 */
hal_status_t hal_dio_toggle(HalDio_HandleType pin);

#ifdef __cplusplus
}
#endif

#endif /* HAL_DIO_H */
