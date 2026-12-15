/**
 * @file    boot_state.h
 * @brief   Boot 运行期状态：Meta 快照 + 活动槽 + PENDING 提交（唯一写 Meta 的地方之一）。
 *
 * @details Boot 只有两处改 Meta：启动决策的 attempts 记账（`boot_select`）与
 *          刷写收尾的 `31 FF03`（本模块）。两处都经 `boot_meta_commit`，双副本
 *          轮换与回读比对由它保证。
 *
 * @warning 本模块**不做启动决策**——它只回答"现在哪个槽是活动槽"和
 *          "把某个槽登记成 PENDING"。决策顺序全部在 `boot_select`。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2b 首版：Meta 快照、活动槽回落 A、FF03 提交 PENDING|
 *
 * @author  binbina
 * @version 1.0.0
 */

#ifndef BCM_BOOT_BOOT_STATE_H
#define BCM_BOOT_BOOT_STATE_H

#include <stdint.h>
#include <stdbool.h>

#include "boot_meta.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  装载 Meta 快照（Boot_Main 在快路径读完后调用）。
 * @param[in] meta  记录；`valid == false` 时忽略其内容。
 * @param[in] valid 双副本是否都有效。
 * @param[in] io    Flash 接缝（本模块保存指针，调用方保证生命周期覆盖整个运行期）。
 * @note   Meta 无效时活动槽回落 **APP_A**（出厂默认）——这样刷写目标固定是 B，
 *         不会出现"Meta 丢了、目标槽也算不出来"的死局。
 */
void BootState_Init(const boot_meta_t *meta, bool valid, const boot_meta_io_t *io);

/** @brief 当前活动槽（0 = A，1 = B）。 */
uint8_t BootState_Active(void);

/** @brief 下载目标槽 = 非活动槽。 */
uint8_t BootState_Target(void);

/** @brief Meta 当前是否有效。 */
bool BootState_Valid(void);

/** @brief 取 Meta 快照（只读，**不要**就地改）。 */
const boot_meta_t *BootState_Meta(void);

/** @brief 取 Flash 接缝（供 boot_select 记账用）。 */
const boot_meta_io_t *BootState_Io(void);

/**
 * @brief  把槽登记为 PENDING（`31 FF03` 的唯一落点）。
 * @param[in] slot 目标槽。
 * @param[in] len  已验证镜像长度（写入 Meta 缓存）。
 * @param[in] crc  已验证镜像 CRC（写入 Meta 缓存）。
 * @return true = 两次提交都成功（状态 + preferred）。
 * @note   先置 PENDING 再置 preferred：反过来会出现"提示指向新槽、状态还是旧的"
 *         中间态；掉电落在中间时，重启会按旧状态走，不会误启动未确认镜像。
 */
bool BootState_CommitPending(uint8_t slot, uint32_t len, uint32_t crc);

#ifdef __cplusplus
}
#endif

#endif /* BCM_BOOT_BOOT_STATE_H */
