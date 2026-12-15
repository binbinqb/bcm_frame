/**
 * @file uds_user.h
 * @brief T16a 参考 UDS 移植：项目隔离端口。
 * @details 单通信任务串行调用，禁止 ISR 并发；静态资源，无阻塞等待。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 参考栈隔离移植与五服务合同适配 |
 */
#ifndef UDS_REF_USER_H
#define UDS_REF_USER_H
#include "uds.h"
/* ★ 必须在这里引入 autoconf：本目录的服务文件只 include 本头，
 *   若 autoconf 缺失，`CONFIG_UDS_SEC_BENCH_PASS` 等宏在编译期就是未定义，
 *   代码会静默走"关闭"分支（2026-11-02 上板：台架直通宏 =y 却仍返回 0x35/0x12）。 */
#include "autoconf.h"
/** @brief 初始化参考实例及静态五服务表；参数合同同 Uds_Init。 */
void Uds_UserInit(UdsType *obj, const Uds_ParamsType *params);
/** @brief 下列服务只允许分发器在最小长度校验后调用；msg 在调用期间有效。
 *  @note  V2.0 起统一返回 @ref Uds_ResultType：老服务恒返回 UDS_RES_DONE（行为与 V1.x 一致），
 *         0x34/0x36/0x37 可返回 PENDING/RCRRP 跨拍。 */
Uds_ResultType UdsService10_SessionControl(UdsType *obj, const uint8_t *msg, uint16_t len,
                                           Uds_OpStatusType op);
Uds_ResultType UdsService11_ResetEcu(UdsType *obj, const uint8_t *msg, uint16_t len,
                                     Uds_OpStatusType op);
Uds_ResultType UdsService22_ReadDataByIdentifier(UdsType *obj, const uint8_t *msg, uint16_t len,
                                                 Uds_OpStatusType op);
Uds_ResultType UdsService27_SecurityAccess(UdsType *obj, const uint8_t *msg, uint16_t len,
                                           Uds_OpStatusType op);
Uds_ResultType UdsService3E_TesterPresent(UdsType *obj, const uint8_t *msg, uint16_t len,
                                          Uds_OpStatusType op);
/** @brief 0x31 RoutineControl：Boot 专用例程表（FF00/F001/FF01/FF03）。
 *  @note  仅 `CONFIG_BOOTLOADER` 工程登记进服务表；App 工程不编本服务。 */
Uds_ResultType UdsService31_RoutineControl(UdsType *obj, const uint8_t *msg, uint16_t len,
                                          Uds_OpStatusType op);
/** @brief 0x34/0x36/0x37：下载事务三件套（共用 obj->download 状态，见 uds_service34_37.c）。
 *  @note  三者都要求**编程会话 + 安全等级 1**，由服务表的 session_mask / security 统一拦；
 *         未开下载就发 0x36/0x37 回 NRC 0x24，后端缺失回 0x22。 */
Uds_ResultType UdsService34_RequestDownload(UdsType *obj, const uint8_t *msg, uint16_t len,
                                            Uds_OpStatusType op);
Uds_ResultType UdsService36_TransferData(UdsType *obj, const uint8_t *msg, uint16_t len,
                                         Uds_OpStatusType op);
Uds_ResultType UdsService37_RequestTransferExit(UdsType *obj, const uint8_t *msg, uint16_t len,
                                                Uds_OpStatusType op);
/** @brief 填 F1F0 槽信息 DID（活动槽/目标槽/两槽状态/两槽版本）。
 *  @param[in] active 活动槽（0=A，1=B）。
 *  @param[in] target 刷写目标槽；App 侧传 0xFF 表示不适用。
 *  @param[in] a_state / b_state 槽状态（boot_meta_state_t 取值）。
 *  @param[in] a_ver / b_ver 槽内镜像版本（低 16 位）。 */
void UdsRefCfg_SetSlotInfo(uint8_t active, uint8_t target, uint8_t a_state,
                           uint8_t b_state, uint16_t a_ver, uint16_t b_ver);
/** @brief 返回静态项目九条 DID；num 非空时写数量，永不返回 NULL。 */
const Uds_DidType *UdsRefCfg_Dids(uint16_t *num);
/** @brief 返回静态三会话共用计时参数；不提供异步处理能力。 */
const Uds_ParamsType *UdsRefCfg_Params(void);
#endif
