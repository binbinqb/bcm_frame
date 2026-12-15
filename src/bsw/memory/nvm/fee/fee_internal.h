/**
 * @file    fee_internal.h
 * @brief   Fee 硬件方法层(Fee_MethodType 5 函数指针)对外声明
 *
 * @details 本模块是 fee middleware 与平台硬件之间唯一的适配层:
 *          5 个 Fee_Internal* 函数被 fee_cfg.c 的 Fee_FlsMethod 表引用,
 *          全部硬件访问走 hal_dflash (hal 层接口), 本层及 fee/nvm 中间件
 *          不直接接触 SDK。
 *
 *          错误语义(FeS_StateType, fee_extra.h):
 *          - FLS_STATE_OK             操作成功
 *          - FLS_STATE_NOT_WRITABLE   目标区域未擦除(不空)
 *          - FLS_STATE_NOT_WRITTEN    读取目标从未写过(全空)
 *          - FLS_STATE_ECC_ERROR      读取时 phrase ECC 失效
 *          - FLS_STATE_PROGRAM_FAIL   编程指令执行失败
 *          - FLS_STATE_READ_BACK_FAIL 编程后回读校验不一致
 *          - FLS_STATE_ERASE_FAIL     擦除执行失败或擦后仍不空
 */

#ifndef _FEE_INTERNAL_H_
#define _FEE_INTERNAL_H_

#include <stdint.h>
#include <stdbool.h>
#include "fee_extra.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 判断区域是否可写(全空): 可写返回 FLS_STATE_OK, 不空返回 FLS_STATE_NOT_WRITABLE */
extern Fls_StateType Fee_InternalIsWriteable(Fee_AddressType sAddr, uint32_t size);

/** @brief 写入数据(逐 8B phrase: 判空+编程+回读三步, 任一失败立即中止) */
extern Fls_StateType Fee_InternalWriteCheck(Fee_AddressType sAddr, uint8_t *buff, uint32_t size);

/** @brief 读取数据: 全空报 NOT_WRITTEN(块从未写过), 否则逐 phrase 验 ECC 后搬运 */
extern Fls_StateType Fee_InternalReadCheckData(Fee_AddressType sAddr, uint8_t *buff, uint32_t size);

/** @brief 擦除一个扇区(1KB): 已空跳过物理擦除, 擦后回读校验 */
extern Fls_StateType Fee_InternalEarseCheckPhrase(Fee_AddressType earseAddr);

/** @brief 计算 CRC8(多项式 0x1D, 初值/终值 0xFF) —— 纯计算, 不摸硬件 */
extern uint8_t Fee_InternalCalcCrc8(void *sAddr, uint32_t size);

#ifdef __cplusplus
}
#endif /* extern "C" */

#endif /* _FEE_INTERNAL_H_ */
