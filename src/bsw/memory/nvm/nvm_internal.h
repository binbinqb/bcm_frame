/**
 * @file    nvm_internal.h
 * @brief   Nvm 硬件方法层对外声明 —— Nvm_MethodType 4 个函数指针的 CVM014x 实现
 *
 * @details nvm 中间件通过 Nvm_MethodType(nvm_extra.h)调用下层 fee:
 *          write/read/getJobResult/getStatus 四个函数在本文件声明、
 *          nvm_internal.c 实现, crc8 直接复用 Fee_InternalCalcCrc8(纯计算)。
 *          本模块使 nvm 与 fee 解耦(nvm -> nvm_internal -> fee -> fee_internal -> hal_dflash),
 *          nvm 中间件本体不接触 fee 类型之外的任何硬件细节。
 */

#ifndef _NVM_INTERNAL_H_
#define _NVM_INTERNAL_H_

#include <stdint.h>
#include <stdbool.h>
#include "nvm_extra.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 向 fee 发起块写请求: 受理成功返回 true(异步, 结果经 getJobResult 轮询) */
extern bool Nvm_WriteMethod(uint16_t blockNumber, uint8_t *dataBuffer, NvmNotificationPtrType notificationPtr);

/** @brief 向 fee 发起块读请求: 受理成功返回 true(异步, 结果经 getJobResult 轮询) */
extern bool Nvm_ReadMethod(uint16_t blockNumber, uint16_t blockOffset, uint8_t *dataBuffer, NvmNotificationPtrType notificationPtr);

/** @brief 透传 fee 最近一次 job 结果(NVM_JobResultType 与 Fee_JobResultType 数值兼容) */
extern NVM_JobResultType Nvm_GetJobResult(void);

/** @brief 透传 fee 模块状态(Nvm_StatusType 与 Fee_StatusType 数值兼容) */
extern Nvm_StatusType Nvm_GetFeeStatus(void);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _NVM_INTERNAL_H_ */
