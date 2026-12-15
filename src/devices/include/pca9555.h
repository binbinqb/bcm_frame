/**
 * @file    pca9555.h
 * @brief   PCA9555 / TCA9539 同族 16 位 I²C 扩展器：寄存器合同
 *
 * @details 两个型号寄存器映射一致（0x00 输入 / 0x02 输出 / 0x04 极性 / 0x06 方向），
 *          但**不宣称完全等价**：上电默认、复位行为与电气参数按型号/批次核对，
 *          本驱动只依赖 cfg 表中的 `out_init/out_mask`，不写死型号差异。
 *
 *          本驱动只做**器件合同**：
 *          - 初始化：先写安全输出锁存 → 清极性 → 再开放输出方向 → 回读校验；
 *          - 读输入：一次 I²C 批读两个端口（16 位），不做逐位读；
 *          - 写输出：影子 + 掩码，只写实际变化的端口；**写成功只证明锁存写访问成功**，
 *            不代表引脚电平或负载动作（合同 7.1）。
 *
 * @note    失败的语义：任何 I²C 错误都会使 `ready=0`、影子失效、代际 +1；
 *          恢复必须显式调用 @ref pca9555_recover，不自动重试（避免"重试掩盖硬件"）。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @ingroup devices
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 首版：初始化顺序/批读/影子掩码写/失效与恢复 |
 * | V1.1.0 | 2026-10-30 | binbina | 区分 PCA9555/TCA9539：新增 `kind` 校验与 `pca9555_get_caps()`（内部上拉有无决定能否靠悬空判开路） |
 */
#ifndef PCA9555_H
#define PCA9555_H

#include <stdint.h>

#include "hal_i2c.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 实例数软件上限（cfg 表长超过它时 init 拒绝） */
#define PCA9555_MAX_DEVS   (4U)

/** @brief 寄存器地址（PCA9555/TCA9539 同族） */
#define PCA9555_REG_INPUT0   (0x00U) /**< 输入端口 0 */
#define PCA9555_REG_OUTPUT0  (0x02U) /**< 输出锁存 0 */
#define PCA9555_REG_POLAR0   (0x04U) /**< 极性反转 0（本驱动统一写 0） */
#define PCA9555_REG_CONFIG0  (0x06U) /**< 方向配置 0（1=输入，0=输出） */

/**
 * @brief 型号能力（**寄存器相同、电气不同**）
 * @note  用途只有一个：判断"能不能靠悬空读高做开路诊断"。
 *        禁止用它去分派不同的寄存器序列 —— 两型号的寄存器映射是一样的，
 *        分两套序列只会制造"只在一颗芯片上测过"的假象。
 */
typedef struct {
    uint8_t kind;           /**< @ref PCA9555_KIND_PCA9555 / @ref PCA9555_KIND_TCA9539 */
    uint8_t internal_pullup;/**< 1=芯片 IO 有内部上拉（PCA9555）；0=TCA9539 */
    uint8_t ext_pull;       /**< 1=板上有外部上拉（来自 cfg） */
    uint8_t open_detect;    /**< 1=可做"悬空判开路"（internal_pullup || ext_pull） */
} pca9555_caps_t;

/** @brief cfg 里的型号取值（必须与 `CFG_IO_EXP_*` 一致） */
#define PCA9555_KIND_PCA9555   (0U)
#define PCA9555_KIND_TCA9539   (1U)

/** @brief 实例状态快照（软件证据，不是芯片状态读取） */
typedef struct {
    uint16_t generation;   /**< 代际：每次 init/recover/失效递增 */
    uint16_t shadow;       /**< 已确认的输出锁存（仅 shadow_valid=1 有意义） */
    int16_t  last_error;   /**< 最近一次完整 HAL 错误码 */
    uint8_t  ready;        /**< 1=已初始化且配置可信 */
    uint8_t  shadow_valid; /**< 1=影子可作为 RMW 基准 */
} pca9555_status_t;

/**
 * @brief 按 cfg 表初始化所有扩展器
 *
 * @retval HAL_OK 全部成功（零实例也成功，且零 I²C 调用）
 * @retval HAL_ERR_ALREADY_INIT 已初始化
 * @retval HAL_ERR_PARAM cfg 不自洽（地址/掩码/实例数）
 * @retval HAL_ERR_I2C_NACK / HAL_ERR_TIMEOUT / HAL_ERR_HARDWARE 首个失败实例的错误
 *
 * @pre hal_i2c_start() 已完成（总线可用）
 */
hal_status_t pca9555_init(void);

/** @brief 实例数（0 表示 cfg 无扩展器） */
uint8_t pca9555_count(void);

/**
 * @brief 批读 16 位输入（一次 I²C 读两个端口）
 * @param[out] bits 位 0~7 = 端口 0，位 8~15 = 端口 1
 * @retval HAL_ERR_NOT_READY 实例未就绪（需 recover）
 */
hal_status_t pca9555_read_inputs(uint8_t id, uint16_t *bits);

/**
 * @brief 掩码写输出（只写实际变化的端口）
 * @param[in] value 目标位值（未置位的位忽略）
 * @param[in] mask  要更新的位
 * @note 只更新成功写入的位；任一端口写失败 ⇒ 影子失效、ready=0、返回错误。
 */
hal_status_t pca9555_write_outputs(uint8_t id, uint16_t value, uint16_t mask);

/** @brief 读取软件证据快照 */
hal_status_t pca9555_get_status(uint8_t id, pca9555_status_t *st);

/**
 * @brief 读取型号能力（判定开路诊断是否成立）
 *
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 未初始化
 * @retval HAL_ERR_PARAM id 越界 / out 为空
 *
 * @note   本函数**不看** `ready`：能力由 cfg 的型号与板级上拉决定，
 *         与当前器件是否在线无关。器件失效时"能不能做开路诊断"这个事实没变。
 */
hal_status_t pca9555_get_caps(uint8_t id, pca9555_caps_t *out);

/**
 * @brief 复位/掉电后重新配置（重写锁存→极性→方向→回读）
 * @note 重新配置前不提供输入读取；恢复后代际 +1，旧影子作废。
 */
hal_status_t pca9555_recover(uint8_t id);

#ifdef __cplusplus
}
#endif

#endif /* PCA9555_H */
