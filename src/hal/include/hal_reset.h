/**
 * @file hal_reset.h
 * @brief 启动期锁存复位原因，提供模块和系统复位接口。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_RESET_H
#define HAL_RESET_H

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 类型定义 */

/**
 * @brief 复位原因（业务枚举, 顺序按业务可读性排列, 与 SDK 枚举值无关）
 * @note HAL_RESET_CAUSE_UNKNOWN 表示未判读到任何源, 排在 NUM 之后, 不参与位掩码/优先级表。
 */
typedef enum {
    HAL_RESET_CAUSE_POR,         /**< 上电复位 */
    HAL_RESET_CAUSE_LVR,         /**< 欠压锁定复位 */
    HAL_RESET_CAUSE_STDBY_EXIT,  /**< 待机唤醒退出复位 */
    HAL_RESET_CAUSE_PIN,         /**< 外部复位引脚复位 */
    HAL_RESET_CAUSE_WDG,         /**< 看门狗超时复位 */
    HAL_RESET_CAUSE_LOCKUP,      /**< 内核 lockup 复位 */
    HAL_RESET_CAUSE_PLL_LOSS,    /**< PLL 失锁复位 */
    HAL_RESET_CAUSE_CMUP,        /**< CMU 监测 PLL 超限复位 */
    HAL_RESET_CAUSE_CMUF,        /**< CMU 监测 FIRC 超限复位 */
    HAL_RESET_CAUSE_CMUS,        /**< CMU 监测 SOSC 超限复位 */
    HAL_RESET_CAUSE_FCCU,        /**< FCCU 故障汇聚复位 */
    HAL_RESET_CAUSE_SYS,         /**< 系统软件复位 */
    HAL_RESET_CAUSE_FLS_INITIAL, /**< Flash 初始化复位 */
    HAL_RESET_CAUSE_MDMAP,       /**< MDM-AP 调试口复位 */
    HAL_RESET_CAUSE_NUM,         /**< 复位原因个数（不含 UNKNOWN） */
    HAL_RESET_CAUSE_UNKNOWN      /**< 未判读到任何源 */
} hal_reset_cause_t;

/** @brief 外设软复位模块（受限接口, 仅列本项目实际使用的外设） */
typedef enum {
    HAL_RESET_MOD_CAN0  = 0,  /**< CAN0 模块复位 */
    HAL_RESET_MOD_CAN1  = 1,  /**< CAN1 模块复位 */
    HAL_RESET_MOD_CAN2  = 2,  /**< CAN2 模块复位 */
    HAL_RESET_MOD_CAN3  = 3,  /**< CAN3 模块复位 */
    HAL_RESET_MOD_ADC0  = 4,  /**< ADC0 模块复位 */
    HAL_RESET_MOD_ADC1  = 5,  /**< ADC1 模块复位 */
    HAL_RESET_MOD_PDB0  = 6,  /**< PDB0 模块复位 */
    HAL_RESET_MOD_PDB1  = 7,  /**< PDB1 模块复位 */
    HAL_RESET_MOD_UART0 = 8,  /**< UART0 模块复位 */
    HAL_RESET_MOD_UART1 = 9,  /**< UART1 模块复位 */
    HAL_RESET_MOD_UART2 = 10, /**< UART2 模块复位 */
    HAL_RESET_MOD_UART3 = 11, /**< UART3 模块复位 */
    HAL_RESET_MOD_SPI0  = 12, /**< SPI0 模块复位 */
    HAL_RESET_MOD_SPI1  = 13, /**< SPI1 模块复位 */
    HAL_RESET_MOD_SPI2  = 14, /**< SPI2 模块复位 */
    HAL_RESET_MOD_SPI3  = 15, /**< SPI3 模块复位 */
    HAL_RESET_MOD_I2C   = 16, /**< I2C 模块复位 */
    HAL_RESET_MOD_PORTA = 17, /**< PORTA 模块复位 */
    HAL_RESET_MOD_PORTB = 18, /**< PORTB 模块复位 */
    HAL_RESET_MOD_PORTC = 19, /**< PORTC 模块复位 */
    HAL_RESET_MOD_PORTD = 20, /**< PORTD 模块复位 */
    HAL_RESET_MOD_PORTE = 21, /**< PORTE 模块复位 */
    HAL_RESET_MOD_FLS   = 22, /**< Flash 模块复位 */
    HAL_RESET_MOD_DMA   = 23, /**< DMA 模块复位 */
    HAL_RESET_MOD_EWM   = 24, /**< EWM 模块复位 */
    HAL_RESET_MOD_MFT0  = 25, /**< MFT0 模块复位 */
    HAL_RESET_MOD_NUM   = 26  /**< 模块个数 */
} hal_reset_module_t;

/* 公共 API */

/**
 * @brief 初始化复位驱动并锁存本次复位原因快照
 * @return @ref hal_status_t
 * @retval HAL_OK 成功(含重复调用的幂等返回; 幂等时不清已锁存快照)
 * @note 必须在 main 最早阶段调用(RCM 复位标志复位后不清零, 越早读越可靠); 当前平台实现无失败路径, 统一按契约返回 status。
 */
hal_status_t hal_reset_init(void);

/**
 * @brief 获取本次复位主原因
 * @return 主原因(多源同置时按诊断优先级取最高者, 见实现注释)
 */
hal_reset_cause_t hal_reset_get_cause(void);

/**
 * @brief 查询某复位原因是否参与本次复位
 * @param [in] src 复位原因(逐位查快照掩码)
 * @param [out] caused 输出: true=该源参与本次复位, false=未参与
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM src 越界或 caused 空指针
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 */
hal_status_t hal_reset_is_caused(hal_reset_cause_t src, bool *caused);

/**
 * @brief 复位原因 → 可读字符串（诊断/日志/shell 共用）
 * @param [in] src 复位原因
 * @return 静态字符串, 越界返回 "UNKNOWN"
 * @note 纯查表转换无失败语义, 保持返回字符串指针。
 */
const char *hal_reset_cause_str(hal_reset_cause_t src);

/**
 * @brief 清除硬件 sticky 位（本次快照保留, 下次复位诊断干净）
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @note 量产流程: 应用读到原因并上报诊断后调用。
 */
hal_status_t hal_reset_clear_cause(void);

/**
 * @brief 整机软复位（NVIC_SystemReset, 触发后不复返）
 * @note 无失败语义, 返回 void。
 */
void hal_reset_system(void);

/**
 * @brief 外设软复位（受限接口: 参数经映射表校验, 越界拒绝）
 * @param [in] mod 外设模块号 @ref hal_reset_module_t
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM mod 越界
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @warning 会使对应外设寄存器回到复位默认值, 调用方须重新初始化该外设。
 */
hal_status_t hal_reset_module(hal_reset_module_t mod);

#ifdef __cplusplus
}
#endif

#endif /* HAL_RESET_H */
