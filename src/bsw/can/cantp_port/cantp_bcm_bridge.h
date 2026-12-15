/**
 * @file cantp_bcm_bridge.h
 * @brief CanTp 适配器内部受控上层桥，不依赖 UDS 核心。
 * @details T16a 首版；静态资源，同一任务串行调用。合同见 T14 §5 与 T16a 补充。
 * @author binbina
 * @version V1.0.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 建立首版三服务核心及受控移植接口 |
 */
#ifndef CANTP_BCM_BRIDGE_H
#define CANTP_BCM_BRIDGE_H
#include "cantp.h"

typedef struct {
    void (*begin)(const cantp_sdu_ref_t *ref); /**< RX 开始；仅泵交付。 */
    void (*received)(const cantp_sdu_ref_t *ref, const cantp_result_t *result,
        const uint8_t *data, uint32_t len, uint32_t completed_at); /**< 唯一 RX 终态。 */
    void (*first)(uint16_t sdu, uint32_t token, uint32_t at); /**< 原始首帧确认。 */
    void (*done)(uint16_t sdu, uint32_t token,
        const cantp_result_t *result); /**< 唯一 TX 终态，保留墓碑。 */
} cantp_bcm_app_t;

/** @brief 登记上层回调，仅在所有槽空闲且 UDS 尚未接管时允许。
 * @param[in] app 非空静态回调表，全部函数必填。
 * @retval CANTP_RET_OK 登记成功。
 * @retval CANTP_RET_PARAM 缺少回调。
 * @retval CANTP_RET_BUSY 已被 UDS 接管。
 */
cantp_ret_t CantpBcm_RegisterApp(const cantp_bcm_app_t *app);
/** @brief 复制完整响应并在 transmit 前登记 token，内部同步失败仍按受理交付。
 * @param[in] sdu 已配置 TX 槽。
 * @param[in] token 非零响应令牌。
 * @param[in] data 完整不可变输入，仅调用期间借用。
 * @param[in] len 1..该槽容量。
 * @retval CANTP_RET_OK 已受理，包括同步终态已锁存，等待泵交付。
 * @retval CANTP_RET_BUSY 旧占用未清退。
 * @retval CANTP_RET_PARAM 参数或所有者非法。
 */
cantp_ret_t CantpBcm_CopyResponse(uint16_t sdu, uint32_t token,
    const uint8_t *data, uint32_t len);
/** @brief 按 token 取消响应，保留墓碑；不直接取消其他代际。
 * @param[in] sdu TX 槽。
 * @param[in] token 当前响应 token。
 * @retval CANTP_RET_OK 已取消。
 * @retval CANTP_RET_NO_DATA 未找到 token 或无活动响应。
 */
cantp_ret_t CantpBcm_CancelResponse(uint16_t sdu, uint32_t token);
/** @brief 查询匹配 token 的 TX 墓碑；token=0 用于尚未发送时的屏障。
 * @param[in] sdu TX 槽。
 * @param[in] token 非零时须匹配当前墓碑。
 * @param[out] status 非空快照。
 * @retval CANTP_RET_OK 取得有效状态。
 * @retval CANTP_RET_NO_DATA token 不匹配。
 * @retval CANTP_RET_PARAM 槽或输出非法。
 */
cantp_ret_t CantpBcm_ResponseStatus(uint16_t sdu, uint32_t token,
    cantp_channel_status_t *status);
/** @brief 归还 UDS 保留的 RX 缓冲，匹配世代才释放。
 * @param[in] sdu RX 槽。
 * @param[in] generation 原接收世代。
 * @retval CANTP_RET_OK 已释放。
 * @retval CANTP_RET_NO_DATA 无匹配保留，计入统计。
 */
cantp_ret_t CantpBcm_ReleaseRequest(uint16_t sdu, uint32_t generation);
#endif
