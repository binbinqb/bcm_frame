/**
 * @file cfg_sig.h
 * @brief Signal Binding 静态表（生成物，勿手改）
 *
 * @details 由 scripts/gen_signals.py 从 DBC + 语义输入生成，重新生成必须逐字节一致。
 *          三张表：layout（每报文）/ binding（每 方向+I-PDU 实例）/ semantic（每信号）。
 *          **本表不含位偏移/位宽/端序**——位布局只由 codec 生成物描述（单一真源）。
 * @note  模式：bench；语义输入已验证：否（台架夹具，不可用于量产）
 *
 * @author  binbina
 *
 * @ingroup cfg_sig
 */

#ifndef CFG_SIG_H
#define CFG_SIG_H

#include <stdint.h>

#include "sig.h"           /* sig_layout_t / sig_binding_t / sig_semantic_t */
#include "bench_codec.h"   /* 类型化初值对象要用 codec 的结构体类型 */

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 信号总数（= 语义表项数；命令面下标上界） */
#define CFG_SIG_NUM          (9U)
/** @brief 布局数（每个 DBC 报文一个） */
#define CFG_SIG_LAYOUT_NUM   (2U)
/** @brief 绑定实例数（方向+I-PDU；同布局收发复用会各算一个） */
#define CFG_SIG_BINDING_NUM  (3U)
/** @brief TX 绑定数（决定影子缓冲个数） */
#define CFG_SIG_TX_BINDING_NUM (1U)

/** @brief 布局 BENCH_STATUS 的下标 */
#define CFG_SIG_LAYOUT_BENCH_STATUS  (0U)
/** @brief 布局 BENCH_CMD 的下标 */
#define CFG_SIG_LAYOUT_BENCH_CMD  (1U)

/** @brief 绑定 BENCH_STATUS_rx（BENCH_STATUS RX，I-PDU 0x0100）的下标 */
#define CFG_SIG_BIND_BENCH_STATUS_RX  (0U)
/** @brief 绑定 BENCH_CMD_tx（BENCH_CMD TX，I-PDU 0x0201）的下标 */
#define CFG_SIG_BIND_BENCH_CMD_TX  (1U)
/** @brief 绑定 BENCH_CMD_rx（BENCH_CMD RX，I-PDU 0x0101）的下标 */
#define CFG_SIG_BIND_BENCH_CMD_RX  (2U)

/* 信号在语义表里的下标（命令面/测试用；业务应使用端口而不是下标） */
#define CFG_SIG_BENCH_STATUS_SIGLEU8  (0U)
#define CFG_SIG_BENCH_STATUS_SIGLEENUM  (1U)
#define CFG_SIG_BENCH_STATUS_SIGBEU16  (2U)
#define CFG_SIG_BENCH_STATUS_SIGLES12  (3U)
#define CFG_SIG_BENCH_STATUS_SIGBES16  (4U)
#define CFG_SIG_BENCH_CMD_CMDU8  (5U)
#define CFG_SIG_BENCH_CMD_CMDS16  (6U)
#define CFG_SIG_BENCH_CMD_CMDSCALED  (7U)
#define CFG_SIG_BENCH_CMD_CMDENUM  (8U)

/**
 * @brief 所有布局结构体的联合体（命令面读取缓冲、TX 影子）
 * @note  用联合体而不是 `uint8_t[最大字节数]`：对齐与大小由编译器按真实类型算，
 *        不会出现"缓冲区比结构体小 4 字节"这类只在某个布局上炸的问题。
 */
typedef union {
    struct bench_codec_bench_status_t bench_status;
    struct bench_codec_bench_cmd_t bench_cmd;
} cfg_sig_frame_u;

const sig_layout_t   *cfg_sig_layout(uint16_t *num);
const sig_binding_t  *cfg_sig_binding(uint16_t *num);
const sig_semantic_t *cfg_sig_semantic(uint16_t *num);

#ifdef __cplusplus
}
#endif

#endif /* CFG_SIG_H */
