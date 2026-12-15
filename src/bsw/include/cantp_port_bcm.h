/**
 * @file cantp_port_bcm.h
 * @brief CanTp 平台装配、测试载荷与终态统计接口。
 * @details T14b 项目接口；静态资源，同一通信任务串行调用。
 * @author binbina
 * @version V1.1.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-01 | binbina | 建立 CanTp 平台配置与适配接口 |
 * | V1.1.0 | 2026-11-01 | binbina | 增加 UDS 独占所有者与交付统计 |
 */
#ifndef CANTP_PORT_BCM_H
#define CANTP_PORT_BCM_H

#include "cantp.h"
#include "hal_comm.h"

#define CANTP_BCM_SLOT_COUNT (4U)
/* Q/FT R487 §9.14.3.5：maxNumberOfBlockLength **≥1 KB 且含 SID+BSC 两字节**，
 * 所以单槽必须能装下 1024 B 的完整请求。512 会让测试仪按规范发来的块直接 OVERFLOW。
 * 代价：4 个槽 × +512 B = +2 KiB RAM。 */
#define CANTP_BCM_BUFFER_SIZE (1024U)

typedef struct {
    uint32_t tx_accepted; /**< CanIf 受理帧数。 */
    uint32_t tx_busy; /**< 忙重试帧数。 */
    uint32_t tx_rejected; /**< 不可重试拒绝数。 */
    uint32_t tx_confirmed; /**< 匹配的成功确认数。 */
    uint32_t tx_failed; /**< 匹配的失败确认数。 */
    uint32_t late_confirm; /**< 未知或空表确认数。 */
    uint32_t rx_routed; /**< 按 RxPduId 分派数。 */
    uint32_t loss_changes; /**< 真实丢帧世代变化数。 */
    uint32_t echo_sent; /**< 回显受理事务数。 */
    uint32_t echo_dropped; /**< 回显关闭或发送槽忙丢弃数。 */
    uint32_t done[CANTP_BCM_SLOT_COUNT]; /**< 各槽唯一终态次数。 */
    cantp_result_t last[CANTP_BCM_SLOT_COUNT]; /**< 最近终态；同步拒绝时补充 HAL 原码。 */
    uint32_t app_delivered; /**< 已交付上层 RX 终态。 */
    uint32_t app_release_miss; /**< 世代不匹配或重复归还。 */
    uint32_t app_timeout; /**< 整块接收 2000 ms 超时。 */
    uint32_t app_stuck; /**< 已交付但上层超过 2000 ms 未归还（该端点被占住的指示器）。 */
    uint8_t app_owner; /**< 0 测试生产者；1 UDS 独占。 */
    uint8_t echo_enabled; /**< 1 表示回显开启。 */
} cantp_bcm_stats_t;


/** @brief 在 CanIf 初始化后、CAN 启动前校验配置并注册 TP 链路。
 * @retval HAL_OK 初始化成功或已初始化。
 * @retval HAL_ERR_PARAM 静态表或核心配置非法；装配必须停止。
 * @retval HAL_ERR_NOT_READY CAN0 尚未初始化；装配必须停止。
 * @retval HAL_ERR_BUSY 链路被其他所有者占用；装配必须停止。
 */
hal_status_t CantpBcm_Init(void);

/** @brief 在 CanIf 周期项后调用，最大间隔 5 ms；未初始化时无操作。
 * @note 串行执行下层服务、loss 检测、核心推进和延迟回显，无等待。
 */
void CantpBcm_MainFunction(void);

/** @brief 使用独占静态缓冲发送递增测试字节；终态前禁止修改源。
 * @param[in] sdu TX 槽 1 或 3。
 * @param[in] len 1..该槽 max_sdu，最大 512 字节。
 * @param[in] seed 首字节 0..255，后续模 256 递增。
 * @retval CANTP_RET_OK 事务正在推进，不表示已发送。
 * @retval CANTP_RET_NOT_INIT 尚未初始化。
 * @retval CANTP_RET_PARAM 非 TX 槽或长度为零。
 * @retval CANTP_RET_OVERFLOW 长度超过槽容量。
 * @retval CANTP_RET_BUSY 槽、租约或旧下层占用尚未清退。
 * @retval CANTP_RET_LOWER_FAIL 下层拒绝，事务已终结；统计保留 HAL 原码。
 * @retval CANTP_RET_NOT_READY 源或准备时间不满足合同。
 */
cantp_ret_t CantpBcm_SendPattern(uint16_t sdu, uint16_t len, uint8_t seed);

/** @brief 开关延迟回显；已开始的 TX 继续按原合同清退。
 * @param[in] enabled true 开启；false 关闭并释放待回显 RX 快照。
 */
void CantpBcm_EchoSet(bool enabled);

/** @brief 读取任务上下文统计快照；不清零，上电清零。
 * @param[out] out 非空输出对象；NULL 时无操作。
 */
void CantpBcm_GetStats(cantp_bcm_stats_t *out);

typedef enum {
    CANTP_BCM_OWNER_TEST = 0, /**< 独立 TP 验收，允许 echo。 */
    CANTP_BCM_OWNER_UDS /**< UDS 独占，不允许退回测试所有者。 */
} cantp_bcm_owner_t;

/** @brief 将空闲适配器不可逆地交给 UDS；必须先登记内部上层回调。
 * @param[in] owner TEST 或 UDS；UDS 接管后 TEST 被拒绝。
 * @retval CANTP_RET_OK 设置成功。
 * @retval CANTP_RET_BUSY 有旧租约或下层占用，或试图抢回所有权。
 * @retval CANTP_RET_PARAM 无效所有者或未登记回调。
 * @retval CANTP_RET_NOT_INIT 尚未初始化。
 */
cantp_ret_t CantpBcm_SetAppOwner(cantp_bcm_owner_t owner);

#endif
