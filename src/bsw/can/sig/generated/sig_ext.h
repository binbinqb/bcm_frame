/**
 * @file sig_ext.h
 * @brief Signal Binding 类型化包装（生成物，勿手改）
 *
 * @details 每个绑定生成三类包装：rx_read / tx_write / tx_request。
 *          业务与 RTE 只调这些函数，不接触 codec 的 pack/unpack，也不需要知道 PDU 号。
 *          字段访问表只给命令面（sig list / sig set）用，业务不要用下标访问。
 *
 * @author  binbina
 *
 * @ingroup bsw_sig
 */

#ifndef SIG_EXT_H
#define SIG_EXT_H

#include <stdbool.h>
#include <stdint.h>

#include "sig.h"
#include "cfg_sig.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 一个信号字段的读写访问（命令面用；返回 false = 越界拒绝） */
typedef struct {
    int32_t (*get)(const void *frame);        /**< 读原始值 */
    bool    (*set)(void *frame, int32_t raw); /**< 写原始值（越界不写） */
} sig_field_acc_t;

/**
 * @brief 按布局取字段访问表（命令面用）
 * @param[in] layout 布局下标
 * @return 表指针（项数 = 该布局 sig_num）；越界返回 NULL
 */
const sig_field_acc_t *sig_acc(uint8_t layout);

/** @brief 布局 BENCH_STATUS 的字段访问表（5 项，下标相对该布局首个信号） */
const sig_field_acc_t *sig_bench_status_acc(void);

/** @brief 布局 BENCH_CMD 的字段访问表（4 项，下标相对该布局首个信号） */
const sig_field_acc_t *sig_bench_cmd_acc(void);

/* ── 类型化读写包装 ── */
/**
 * @brief 读 BENCH_STATUS（RX，I-PDU 0x0100）
 * @param[out] out  解包后的整帧（首帧前为矩阵初值）
 * @param[out] info 质量/观测时刻/接收序号（可为 NULL）
 */
hal_status_t sig_bench_status_rx_read(struct bench_codec_bench_status_t *out, sig_info_t *info);

/**
 * @brief 写 BENCH_CMD 整帧（TX，I-PDU 0x0201）；不触发发送
 * @param[in] in 整帧；字段越界返回 HAL_ERR_PARAM 且不写缓冲
 */
hal_status_t sig_bench_cmd_tx_write(const struct bench_codec_bench_cmd_t *in);
/**
 * @brief 请求发送 BENCH_CMD（仅事件型 PDU；周期型返回 HAL_ERR_PARAM）
 */
hal_status_t sig_bench_cmd_tx_request(void);

/**
 * @brief 读 BENCH_CMD（RX，I-PDU 0x0101）
 * @param[out] out  解包后的整帧（首帧前为矩阵初值）
 * @param[out] info 质量/观测时刻/接收序号（可为 NULL）
 */
hal_status_t sig_bench_cmd_rx_read(struct bench_codec_bench_cmd_t *out, sig_info_t *info);

#ifdef __cplusplus
}
#endif

#endif /* SIG_EXT_H */
