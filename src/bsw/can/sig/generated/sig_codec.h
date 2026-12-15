/**
 * @file sig_codec.h
 * @brief codec 适配器声明（生成物，勿手改）
 *
 * @details 每个布局三个适配器：把 `void *` 收窄成具体结构体类型，再调 cantools
 *          生成的 pack/unpack/init。**定义在 bsw 的 sig_ext.c**，cfg_sig.c
 *          只引用函数指针 —— cfg 层不允许出现业务/适配逻辑。
 *
 * @author  binbina
 *
 * @ingroup bsw_sig
 */

#ifndef SIG_CODEC_H
#define SIG_CODEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief BENCH_STATUS 的 codec 适配器（实现在 sig_ext.c） */
int  sig_codec_unpack_0(void *dst, const uint8_t *data, size_t len);
int  sig_codec_pack_0(uint8_t *data, size_t len, const void *src);
void sig_codec_init_0(void *dst);
bool sig_codec_validate_0(const void *frame);

/** @brief BENCH_CMD 的 codec 适配器（实现在 sig_ext.c） */
int  sig_codec_unpack_1(void *dst, const uint8_t *data, size_t len);
int  sig_codec_pack_1(uint8_t *data, size_t len, const void *src);
void sig_codec_init_1(void *dst);
bool sig_codec_validate_1(const void *frame);

#ifdef __cplusplus
}
#endif

#endif /* SIG_CODEC_H */
