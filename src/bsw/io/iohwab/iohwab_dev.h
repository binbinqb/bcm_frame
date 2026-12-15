/**
 * @file    iohwab_dev.h
 * @brief   IoHwAb ↔ 器件层接缝：按路径类型执行一次端点访问
 *
 * @details 为什么需要这一层（而不是让 IoHwAb 直接 include 各器件头）：
 *          - IoHwAb 只认"路径 + 端点"，不认 RS2260 的 A/B/C 或 PCA9555 的寄存器；
 *          - 器件层只认"自己的协议"，不认信号极性/去抖/质量；
 *          - 资源独占与"选通→稳定→读"的时序只在这一层编排（合同 4.1/5）。
 *
 *          本期实现三种路径：DIRECT（MCU 引脚/ADC）、MUX（RS2260）、EXP（PCA9555 族）。
 *          **MUX 采用两阶段非阻塞**：第一次调用只选通并算出到期时刻，返回
 *          `HAL_ERR_NOT_READY`；到期后的下一次调用才读 COM。理由：不能在周期任务里
 *          忙等 settle（合同 6），而 IoHwAb 的采样本来就是按周期推进的。
 *
 * @section seam_status 状态码语义（**这一层最重要的约定**）
 *
 *          | 返回值 | 含义 | 调用方应做什么 |
 *          |---|---|---|
 *          | `HAL_OK` | 拿到值 | 正常使用 |
 *          | `HAL_ERR_NOT_READY` | **仅表示 MUX 正在稳定**（已受理、下轮再来） | 本轮跳过，**不记错误** |
 *          | `HAL_ERR_BUSY` | 该组正被另一通道占用 | 本轮跳过，下轮重试 |
 *          | 其它负码 | 真故障（含扩展器未就绪/失效） | 按错误发布，**不许当"还没好"吞掉** |
 *
 *          关键是最后一条：`pca9555` 的 `HAL_ERR_NOT_READY`（器件失效、需显式 recover）
 *          **在本层被改写成 `HAL_ERR_HARDWARE`**。否则上层会把"器件坏了"当成
 *          "正在稳定"，信号一路 STALE 而没有任何 ERROR（N 轮 P0-3 的同类漏洞再犯）。
 *
 * @warning 单调度者假设：内部有每组一份的作业状态与每实例一份的输入缓存，不允许并发调用。
 *
 * @author  binbina
 * @version V2.2.0
 *
 * @ingroup bsw_io
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 首版：DIRECT/MUX/EXP 分派；MUX 两阶段；EXP 批读与掩码写 |
 * | V2.0.0 | 2026-10-30 | binbina | 组作业模型（一次选通服务整组 COM）、作业期限与终态、真实完成起算 |
 * | V2.1.0 | 2026-10-30 | binbina | 扩展器**按周期批读缓存**（同周期多次读只发一次 I²C）；器件未就绪改写为 HARDWARE；新增 `IohwabDev_OutputGen` 供输出去重判代际 |
 * | V2.2.0 | 2026-10-30 | binbina | 新增 `IohwabDev_ExpCanDetectOpen`：把 PCA9555/TCA9539 的**上拉差异**变成可判定的能力位 |
 */
#ifndef IOHWAB_DEV_H
#define IOHWAB_DEV_H

#include <stdint.h>

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化接缝：校验 cfg 与器件实例数量，初始化已启用的器件
 *
 * @retval HAL_OK 成功（零器件也成功，且零 HAL 调用）
 * @retval HAL_ERR_PARAM cfg 与编译开关不一致（有组/有扩展器但驱动未编入）
 * @retval 器件初始化错误（首个失败者）
 */
hal_status_t IohwabDev_Init(void);

/**
 * @brief 读一次数字输入（**物理电平**，极性由 IoHwAb 解释）
 *
 * @param[in]  route_idx 路径下标
 * @param[out] phys      0/1（低/高）
 * @param[in]  now_ms    当前毫秒时基（MUX 的两阶段判定用）
 *
 * @retval HAL_ERR_NOT_READY MUX 已选通但未到稳定时刻（**不是错误**，下轮再来）
 * @retval HAL_ERR_BUSY      该组正被另一通道占用
 */
hal_status_t IohwabDev_ReadDin(uint16_t route_idx, uint8_t *phys, uint32_t now_ms);

/** @brief 读一次模拟输入（MUX_AIN 走同一两阶段） */
hal_status_t IohwabDev_ReadAin(uint16_t route_idx, uint16_t *raw, uint32_t now_ms);

/** @brief 写一次数字输出（物理电平） */
hal_status_t IohwabDev_WriteDout(uint16_t route_idx, uint8_t phys);

/**
 * @brief 取该路径背后器件的**输出代际**（输出去重必须看它）
 *
 * @param[in]  route_idx 路径下标（必须是 *_DOUT 类路径）
 * @param[out] gen       代际值（非 NULL）
 *
 * @retval HAL_OK 成功；`*gen` 有效
 * @retval HAL_ERR_PARAM 非输出路径 / gen 为空 / 配置越界
 *
 * @note   **为什么需要代际**：IoHwAb 用"值没变"跳过硬件写（板级实测把 11 万次写压到几百）。
 *         但扩展器被 NACK 后 `recover()` 会**重新配置方向与锁存**，引脚可能已经不是
 *         上一次写的值；此时若仍按"值没变"跳过，就是拿旧证据声称新状态（N 轮 P0-5）。
 *         代际一变，去重条件自动失效，下一次写必然落到器件。
 * @note   DIRECT 路径恒返回 0：MCU 引脚不存在"器件复位"这回事，去重照常生效。
 * @note   器件**失效**时 `pca9555` 也会 +1 代际，所以"失效 → 恢复 → 同值写"同样会重写。
 */
hal_status_t IohwabDev_OutputGen(uint16_t route_idx, uint32_t *gen);

/**
 * @brief 该扩展器能否靠"悬空读高"判断开路
 *
 * @param[in]  instance 扩展器实例（cfg 下标）
 * @param[out] ok       1=能（芯片有内部上拉，或板上有外部上拉）；0=不能
 *
 * @retval HAL_OK 成功（`*ok` 有效）
 * @retval HAL_ERR_PARAM 实例越界 / ok 为空 / 未编入扩展器驱动
 *
 * @note   **为什么需要它**：PCA9555 的 IO 有内部上拉，悬空读高；
 *         TCA9539 没有 —— 悬空读数是**不确定**的。所以"开路诊断"在
 *         `TCA9539 + 无外部上拉` 的板子上根本不成立。软件不得替硬件许诺：
 *         `IoHwAb_Init` 会据此拒绝"声明了开路能力、但硬件做不到"的配置。
 */
hal_status_t IohwabDev_ExpCanDetectOpen(uint8_t instance, uint8_t *ok);

/** @brief 诊断：某 MUX 组是否有待完成的选通（0=空闲） */
uint8_t IohwabDev_MuxBusy(uint8_t gid);

#ifdef __cplusplus
}
#endif

#endif /* IOHWAB_DEV_H */
