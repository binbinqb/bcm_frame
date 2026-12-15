/**
 * @file hal_clock.h
 * @brief 管理外设门控、分频与频率查询。系统时钟树由启动代码配置。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_CLOCK_H
#define HAL_CLOCK_H

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 时钟源（平台无关） */
typedef enum {
    HAL_CLOCK_SRC_NONE    = 0,  /**< 无源选择（仅门控类外设时钟用） */
    HAL_CLOCK_SRC_SOSC    = 1,  /**< 外部晶振 */
    HAL_CLOCK_SRC_FIRC    = 2,  /**< 内部快速 RC（48M） */
    HAL_CLOCK_SRC_SIRC    = 3,  /**< 内部慢速 RC（8M） */
    HAL_CLOCK_SRC_PLL     = 4,  /**< 锁相环输出 */

    /* DIV2 族：通信外设（UART/SPI/I2C）的可选源 */
    HAL_CLOCK_SRC_SOSC_DIV2 = 5,  /**< SOSC/2 */
    HAL_CLOCK_SRC_PLL_DIV2  = 6,  /**< PLL/2 */
    HAL_CLOCK_SRC_FIRC_DIV2 = 7,  /**< FIRC/2 */
    HAL_CLOCK_SRC_SIRC_DIV2 = 8   /**< SIRC/2 */
} hal_clock_source_t;

typedef enum {
    /* —— 只读：系统时钟树（SystemInit 所有）—— */
    HAL_CLOCK_SYS  = 0,   /**< 系统时钟 clk_sys */
    HAL_CLOCK_CORE = 1,   /**< 内核时钟 clk_core */
    HAL_CLOCK_APB  = 2,   /**< 总线时钟 clk_apb（FlexCAN 工作时钟，无独立枚举） */
    HAL_CLOCK_FLS  = 3,   /**< Flash 时钟 clk_fls */
    HAL_CLOCK_SOSC = 4,   /**< 外部晶振 */
    HAL_CLOCK_FIRC = 5,   /**< 内部快速 RC */
    HAL_CLOCK_SIRC = 6,   /**< 内部慢速 RC */
    HAL_CLOCK_PLL  = 7,   /**< 锁相环输出 */

    /* —— SCG 分频器时钟（hal_clock 按需门控）—— */
    HAL_CLOCK_SOSC_DIV1 = 8,  /**< SOSC_DIV1 */
    HAL_CLOCK_SOSC_DIV2 = 9,  /**< SOSC_DIV2 */
    HAL_CLOCK_FIRC_DIV1 = 10, /**< FIRC_DIV1 */
    HAL_CLOCK_FIRC_DIV2 = 11, /**< FIRC_DIV2 */
    HAL_CLOCK_SIRC_DIV1 = 12, /**< SIRC_DIV1 */
    HAL_CLOCK_SIRC_DIV2 = 13, /**< SIRC_DIV2 */
    HAL_CLOCK_PLL_DIV1  = 14, /**< PLL_DIV1 */
    HAL_CLOCK_PLL_DIV2  = 15, /**< PLL_DIV2（节点名，实际分频由 cfg 表 div 决定） */

    /* —— 源选择类（UART/SPI/I2C）：源 = *_DIV2 族，无分频 —— */
    HAL_CLOCK_UART0 = 16, /**< UART0 */
    HAL_CLOCK_UART1 = 17, /**< UART1 */
    HAL_CLOCK_UART2 = 18, /**< UART2 */
    HAL_CLOCK_UART3 = 19, /**< UART3 */
    HAL_CLOCK_SPI0  = 20, /**< SPI0 */
    HAL_CLOCK_SPI1  = 21, /**< SPI1 */
    HAL_CLOCK_SPI2  = 22, /**< SPI2 */
    HAL_CLOCK_I2C   = 23, /**< I2C */

    /* —— 源 + 分频类（ADC）—— */
    HAL_CLOCK_ADC0  = 24, /**< ADC0 */
    HAL_CLOCK_ADC1  = 25, /**< ADC1 */

    /* —— 仅门控类（APB/CORE 时钟域外设）—— */
    HAL_CLOCK_PORTA    = 26,   /**< GPIO 端口 A 时钟 */
    HAL_CLOCK_PORTB    = 27,   /**< GPIO 端口 B 时钟 */
    HAL_CLOCK_PORTC    = 28,   /**< GPIO 端口 C 时钟 */
    HAL_CLOCK_PORTD    = 29,   /**< GPIO 端口 D 时钟 */
    HAL_CLOCK_PORTE    = 30,   /**< GPIO 端口 E 时钟 */
    HAL_CLOCK_PDB0     = 31,   /**< ADC 触发器 0 */
    HAL_CLOCK_PDB1     = 32,   /**< ADC 触发器 1 */
    HAL_CLOCK_PWMLITE0 = 33,   /**< PWM Lite 输出 0 */
    HAL_CLOCK_PWMLITE1 = 34,   /**< PWM Lite 输出 1 */
    HAL_CLOCK_PWMLITE2 = 35,   /**< PWM Lite 输出 2 */
    HAL_CLOCK_PWMLITE3 = 36,   /**< PWM Lite 输出 3 */
    HAL_CLOCK_PWMLITE4 = 37,   /**< PWM Lite 输出 4 */
    HAL_CLOCK_DMA      = 38,   /**< eDMA */
    HAL_CLOCK_DMAMUX   = 39,   /**< DMAMUX */
    HAL_CLOCK_CMU_PLL  = 40,   /**< CMU 监测 PLL（hal_cmu 用） */
    HAL_CLOCK_CMU_FIRC = 41,   /**< CMU 监测 FIRC（hal_cmu 用） */
    HAL_CLOCK_CMU_SOSC = 42,   /**< CMU 监测 SOSC（hal_cmu 用） */

    HAL_CLOCK_NUM      /**< 时钟名个数 */
} hal_clock_name_t;

/* 配置表项（cfg_clock.c 中定义，纯数据） */
typedef struct hal_clock_cfg_item {
    hal_clock_name_t   name;   /**< 目标时钟名 */
    hal_clock_source_t source; /**< 时钟源（仅门控类填 HAL_CLOCK_SRC_NONE） */
    uint32_t           div;    /**< 分频（无分频能力的外设填 1） */
    bool               enable; /**< 是否使能 */
} hal_clock_cfg_item_t;

typedef enum {
    HAL_CLOCK_ERR_NONE     = 0,  /**< 无错误 */
    HAL_CLOCK_ERR_NOT_INIT = 1,  /**< 模块未初始化 */
    HAL_CLOCK_ERR_PARAM    = 2,  /**< 参数/能力校验失败（源或分频非法） */
    HAL_CLOCK_ERR_STARTUP  = 3,  /**< 启动时钟树自检失败（SystemInit 结果异常） */
    HAL_CLOCK_ERR_DIVIDER  = 4,  /**< SCG 分频器配置/自动使能失败 */
    HAL_CLOCK_ERR_CONFIG   = 5,  /**< 底层 ConfigureClock 返回失败 */
    HAL_CLOCK_ERR_READBACK = 6   /**< 配置后回读频率失败 */
} hal_clock_err_stage_t;

typedef struct {
    hal_clock_err_stage_t stage; /**< 失败阶段 */
    hal_clock_name_t      name;  /**< 涉及时钟（参数错误时为非法入参本身） */
    uint16_t              item;  /**< 配置表下标（非表驱动调用时为 0） */
} hal_clock_err_t;

/* API（由 hal_clock_<mcu>.c 实现） */

/**
 * @brief 初始化时钟模块
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（含重复调用的幂等返回）
 * @retval HAL_ERR_CLOCK_SRC_INVALID SOSC 未起振/频率不符（查晶振与负载电容）
 * @retval HAL_ERR_CLOCK_PLL_LOCK_FAIL PLL 未锁定（派生 SYS/CORE/APB 频率不符）
 */
hal_status_t hal_clock_init(void);

/**
 * @brief 批量应用配置表（cfg_clock.c）
 * @return @ref hal_status_t
 * @retval HAL_OK 全部配置成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_PARAM 条目参数/能力校验失败
 * @retval HAL_ERR_HARDWARE 底层配置或回读失败
 */
hal_status_t hal_clock_cfg_apply(void);

/**
 * @brief 按配置表登记项使能外设时钟并返回其频率（外设驱动统一入口）
 * @param [in] name 外设时钟名（如 HAL_CLOCK_UART2）
 * @param [out] freq 输出频率（Hz），可为 NULL（不关心频率时）
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_PARAM 未登记 / 登记为 enable=false / 参数非法
 * @retval HAL_ERR_HARDWARE 底层配置或回读失败
 */
hal_status_t hal_clock_enable(hal_clock_name_t name, uint32_t *freq);

/**
 * @brief 关闭外设时钟（低功耗/故障恢复用）
 * @param [in] name 外设时钟名
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM 未登记 / 参数非法
 * @retval HAL_ERR_HARDWARE 底层配置失败
 * @note 按配置表登记项的源/分频保持不变，仅关闭门控。
 */
hal_status_t hal_clock_disable(hal_clock_name_t name);

/**
 * @brief 运行时重配某个外设/SCG 分频器时钟（shell 调试用）
 * @param [in] name 时钟名（外设或 SCG 分频器）
 * @param [in] src 时钟源（按分类规则）
 * @param [in] div 分频（按分类规则，无分频能力填 1）
 * @param [in] enable 是否使能
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_PARAM 时钟名/源/分频不符合能力分类规则
 * @retval HAL_ERR_HARDWARE 底层配置或回读失败
 */
hal_status_t hal_clock_configure(hal_clock_name_t name, hal_clock_source_t src,
                                 uint32_t div, bool enable);

/**
 * @brief 查询某个时钟当前频率（任意时钟名，含系统时钟树，只读）
 * @param [in] name 时钟名
 * @param [out] freq 输出频率（Hz）
 * @return @ref hal_status_t
 * @retval HAL_OK 成功（freq 有效）
 * @retval HAL_ERR_PARAM freq 空指针 / 时钟名非法
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_NOT_READY 时钟未使能（正常查询结果，如未启动的外设）
 * @note 只读查询失败不记入 last_error（错误记录只反映配置类失败）。
 */
hal_status_t hal_clock_get_freq(hal_clock_name_t name, uint32_t *freq);

/**
 * @brief 取最近一次错误记录（量产诊断，shell 打印用）
 * @return 错误记录指针（恒非 NULL，stage=NONE 表示无错误）
 */
const hal_clock_err_t *hal_clock_get_last_error(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_CLOCK_H */
