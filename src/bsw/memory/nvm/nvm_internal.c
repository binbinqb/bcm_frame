/**
 * @file    nvm_internal.c
 * @brief   Nvm 硬件方法层 —— Nvm_MethodType 各函数指针的实现(全部转发到 fee)
 *
 * @details 与 nvm_demo/src/nvm_internal.c 逻辑一致: 4 个方法均为对 fee 对象
 *          的薄封装, 无本地状态、无硬件访问。notificationPtr 在同步受理模型
 *          下暂不使用(fee 受理即返回), 保留参数以对齐 Nvm_MethodType 签名。
 */

/*******************************************************************************
 * the includes
 ******************************************************************************/

#include <stddef.h>
#include "nvm_extra.h"
#include "fee_cfg.h"
#include "fee.h"
#include "nvm_internal.h"

/*******************************************************************************
 * the functions
 ******************************************************************************/

bool Nvm_WriteMethod(uint16_t blockNumber, uint8_t *dataBuffer, NvmNotificationPtrType notificationPtr)
{
    bool ret = false;

    /* fee 受理写请求即返回 OK; 实际完成由 Nvm_MainFunction 轮询 getJobResult 得知 */
    (void)notificationPtr;
    if (FEE_RETURN_OK == Fee_Write(&fee, blockNumber, dataBuffer, NULL)) {
        ret = true;
    } else {
        /* 受理失败(如 fee 忙/块号非法): 上层状态机走 NOT_OK 分支 */
    }

    return ret;
}

bool Nvm_ReadMethod(uint16_t blockNumber, uint16_t blockOffset, uint8_t *dataBuffer, NvmNotificationPtrType notificationPtr)
{
    bool ret = false;

    (void)notificationPtr;
    if (FEE_RETURN_OK == Fee_Read(&fee, blockNumber, blockOffset, dataBuffer, NULL)) {
        ret = true;
    } else {
        /* 受理失败: 同上, 交由上层状态机处理 */
    }

    return ret;
}

NVM_JobResultType Nvm_GetJobResult(void)
{
    /* Fee_JobResultType 与 NVM_JobResultType 枚举值一一对应(OK/NOT_OK/PENDING/...) */
    return (NVM_JobResultType)Fee_GetJobResult(&fee);
}

Nvm_StatusType Nvm_GetFeeStatus(void)
{
    /* Fee_StatusType 与 Nvm_StatusType 数值对应(IDLE/READ/WRITE/GC/ERROR) */
    return (Nvm_StatusType)Fee_GetStatus(&fee);
}
