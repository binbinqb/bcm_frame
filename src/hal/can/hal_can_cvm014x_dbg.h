/**
 * @file    hal_can_cvm014x_dbg.h
 * @brief   CAN **平台寄存器级**调试数据契约（MCAL 侧，**不属于 L1 / 标准层**）
 * @author  binbina
 * @version 1.0.1
 * @ingroup hal_can
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_CAN_CVM014X_DBG_H
#define HAL_CAN_CVM014X_DBG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 通道关键寄存器实时快照(原始值, 位域分解由命令面负责)
 * @details 12 个字段逐个对应 FlexCAN 寄存器; 位域含义见各字段注释。
 * @note 仅前两个 TX 邮箱的 CS/ID 被展示（数组维度 2，`tx_mb_num` 恒为 2）。
 */
typedef struct {
    uint32_t mcr;        /**< MCR: MDIS(31)/FRZ(30)/HALT(28)/NOTRDY(27)/FRZACK(24)/MAXMB(6:0) */
    uint32_t ctrl1;      /**< CTRL1: PRESDIV(31:24)/段时序/CLKSRC(13)/ERRMSK(14)/LPB(12) */
    uint32_t cbt;        /**< CBT: FD 位时序（经典 CAN 时序在 CTRL1） */
    uint32_t ecr;        /**< ECR: bit15:8=REC 接收错误计数, bit7:0=TEC 发送错误计数 */
    uint32_t esr1;       /**< ESR1: FLTCONF(5:4)/BOFFINT(2)/ERRINT(1)/各类错误标志 */
    uint32_t iflag1;     /**< IFLAG1: 邮箱完成标志位图(bit n = MBn, 仅覆盖 MB0~31) */
    uint32_t iflag2;     /**< IFLAG2(reg1): MB32~63 完成标志位图 —— TX MB34~37 的完成标志在此 */
    uint32_t imask1;     /**< IMASK1: 邮箱中断使能位图 */
    uint32_t rxmgmask;   /**< RXMGMASK: 接收全局掩码 */
    uint32_t tx_cs[2];   /**< TX 邮箱 CS 字原始值(CODE[27:24]/IDE(21)/RTR(20)/DLC(19:16)) */
    uint32_t tx_id[2];   /**< TX 邮箱 ID 字原始值 */
    uint8_t  tx_mbno[2]; /**< 两个 TX 邮箱的**实际 MB 号**（诊断定位用） */
} hal_can_cvm014x_regs_t;

/**
 * @brief 通道历史死因快照（init 尾 / 发送超时各抓一次，覆盖式）
 * @see `monitor` / `reg` 命令的显示来源。
 */
typedef struct {
    uint32_t mcr;        /**< MCR 原始值（MDIS/FRZ/HALT/MAXMB —— 引擎开关与邮箱数） */
    uint32_t ctrl1;      /**< CTRL1 原始值（bit13=CLKSRC + 位时序） */
    uint32_t ecr;        /**< ECR 原始值（TEC/REC 错误计数） */
    uint32_t esr1;       /**< ESR1 原始值（FLTCONF 状态 + 错误类型标志） */
    uint32_t iflag1;     /**< IFLAG1 原始值（MB 完成标志位图） */
    uint8_t  valid;      /**< 0 = 未抓取；1 = 已抓取（`init` 尾置位） */
} hal_can_cvm014x_snap_t;

/** @brief 单实例平台级调试信息（三个访问器一次给全） */
typedef struct {
    hal_can_cvm014x_regs_t live;       /**< 实时寄存器快照 */
    hal_can_cvm014x_snap_t hist;       /**< 历史死因快照 */
    uint32_t               err_status; /**< 最近一次**错误状态字**（硬件位图；错误 ISR 写入） */
} hal_can_cvm014x_dbg_t;

/** @brief 取 CAN0 的平台调试信息（只读，无副作用） */
void hal_can0_cvm014x_get_dbg(hal_can_cvm014x_dbg_t *out);
/** @brief 取 CAN1 的平台调试信息（只读，无副作用） */
void hal_can1_cvm014x_get_dbg(hal_can_cvm014x_dbg_t *out);
/** @brief 取 CAN2 的平台调试信息（只读，无副作用） */
void hal_can2_cvm014x_get_dbg(hal_can_cvm014x_dbg_t *out);

#ifdef __cplusplus
}
#endif

#endif /* HAL_CAN_CVM014X_DBG_H */
