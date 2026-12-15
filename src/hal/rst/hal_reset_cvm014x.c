/**
 * @version V1.0.1
 * @file    hal_reset_cvm014x.c
 * @brief   复位管理 HAL — CVM014x 平台实现（业务侧, Application 使用）
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_reset.h"
#include "drivers/reset/reset_drv.h"
#include "drivers/cpu/cva/CVM014x.h"

/* 局部数据 */

/**
 * @brief 复位原因映射表: 业务枚举 → SDK ResetDrv_SourceType
 * @details 业务枚举顺序与 SDK 无关, 全靠本表换算（下标 = hal_reset_cause_t）
 */
static const uint8_t s_src_map[HAL_RESET_CAUSE_NUM] = {
    RESETDRV_SOURCE_POR,          /* HAL_RESET_CAUSE_POR         */
    RESETDRV_SOURCE_LVR,          /* HAL_RESET_CAUSE_LVR         */
    RESETDRV_SOURCE_STDBY_EXIT,   /* HAL_RESET_CAUSE_STDBY_EXIT  */
    RESETDRV_SOURCE_PIN,          /* HAL_RESET_CAUSE_PIN         */
    RESETDRV_SOURCE_WDG,          /* HAL_RESET_CAUSE_WDG         */
    RESETDRV_SOURCE_LOCKUP,       /* HAL_RESET_CAUSE_LOCKUP      */
    RESETDRV_SOURCE_PLL_LOSS,     /* HAL_RESET_CAUSE_PLL_LOSS    */
    RESETDRV_SOURCE_CMUP,         /* HAL_RESET_CAUSE_CMUP        */
    RESETDRV_SOURCE_CMUF,         /* HAL_RESET_CAUSE_CMUF        */
    RESETDRV_SOURCE_CMUS,         /* HAL_RESET_CAUSE_CMUS        */
    RESETDRV_SOURCE_FCCU,         /* HAL_RESET_CAUSE_FCCU        */
    RESETDRV_SOURCE_SYS,          /* HAL_RESET_CAUSE_SYS         */
    RESETDRV_SOURCE_FLS_INITIAL,  /* HAL_RESET_CAUSE_FLS_INITIAL */
    RESETDRV_SOURCE_MDMAP         /* HAL_RESET_CAUSE_MDMAP       */
};

/**
 * @brief 主原因判定优先级表（越靠前越优先上报, 内容为业务枚举）
 * @details 与 hal_reset_cause_t 排列无关, 纯按诊断价值排序
 */
static const hal_reset_cause_t s_prio_order[HAL_RESET_CAUSE_NUM] = {
    HAL_RESET_CAUSE_PLL_LOSS,     /* 1. 故障类源头, 生产最能暴露真问题 */
    HAL_RESET_CAUSE_CMUP,
    HAL_RESET_CAUSE_CMUF,
    HAL_RESET_CAUSE_CMUS,
    HAL_RESET_CAUSE_FCCU,
    HAL_RESET_CAUSE_WDG,          /* 2. 软件/系统类 */
    HAL_RESET_CAUSE_LOCKUP,
    HAL_RESET_CAUSE_SYS,
    HAL_RESET_CAUSE_PIN,          /* 3. 外部触发类 */
    HAL_RESET_CAUSE_MDMAP,
    HAL_RESET_CAUSE_LVR,          /* 4. 电源类 */
    HAL_RESET_CAUSE_POR,
    HAL_RESET_CAUSE_STDBY_EXIT,
    HAL_RESET_CAUSE_FLS_INITIAL
};

/** @brief 外设模块映射表: 业务枚举 → SDK SWRESET 枚举（下标 = hal_reset_module_t） */
static const uint8_t s_mod_map[HAL_RESET_MOD_NUM] = {
    RESETDRV_SWRESET_CAN0,          /* HAL_RESET_MOD_CAN0  */
    RESETDRV_SWRESET_CAN1,          /* HAL_RESET_MOD_CAN1  */
    RESETDRV_SWRESET_CAN2,          /* HAL_RESET_MOD_CAN2  */
    RESETDRV_SWRESET_CAN3,          /* HAL_RESET_MOD_CAN3  */
    RESETDRV_SWRESET_ADC0,          /* HAL_RESET_MOD_ADC0  */
    RESETDRV_SWRESET_ADC1,          /* HAL_RESET_MOD_ADC1  */
    RESETDRV_SWRESET_PDB0,          /* HAL_RESET_MOD_PDB0  */
    RESETDRV_SWRESET_PDB1,          /* HAL_RESET_MOD_PDB1  */
    RESETDRV_SWRESET_UART0,         /* HAL_RESET_MOD_UART0 */
    RESETDRV_SWRESET_UART1,         /* HAL_RESET_MOD_UART1 */
    RESETDRV_SWRESET_UART2,         /* HAL_RESET_MOD_UART2 */
    RESETDRV_SWRESET_UART3,         /* HAL_RESET_MOD_UART3 */
    RESETDRV_SWRESET_SPI0,          /* HAL_RESET_MOD_SPI0  */
    RESETDRV_SWRESET_SPI1,          /* HAL_RESET_MOD_SPI1  */
    RESETDRV_SWRESET_SPI2,          /* HAL_RESET_MOD_SPI2  */
    RESETDRV_SWRESET_SPI3,          /* HAL_RESET_MOD_SPI3  */
    RESETDRV_SWRESET_I2C,           /* HAL_RESET_MOD_I2C   */
    RESETDRV_SWRESET_PORTA,         /* HAL_RESET_MOD_PORTA */
    RESETDRV_SWRESET_PORTB,         /* HAL_RESET_MOD_PORTB */
    RESETDRV_SWRESET_PORTC,         /* HAL_RESET_MOD_PORTC */
    RESETDRV_SWRESET_PORTD,         /* HAL_RESET_MOD_PORTD */
    RESETDRV_SWRESET_PORTE,         /* HAL_RESET_MOD_PORTE */
    RESETDRV_SWRESET_FLS,           /* HAL_RESET_MOD_FLS   */
    RESETDRV_SWRESET_DMA,           /* HAL_RESET_MOD_DMA   */
    RESETDRV_SWRESET_EWM,           /* HAL_RESET_MOD_EWM   */
    RESETDRV_SWRESET_MFT0           /* HAL_RESET_MOD_MFT0  */
};

static ResetDrvType      s_rst;    /**< ResetDrv 驱动对象 */
static hal_reset_cause_t s_cause;  /**< 本次复位主原因（init 锁存, 只读） */
static uint16_t          s_mask;   /**< 全部置位源位掩码（bit i = 业务枚举 i） */
static bool              s_inited; /**< 初始化完成标志 */

/* 接口实现 */

/**
 * @brief 初始化复位驱动并锁存本次复位原因快照
 * @return @ref hal_status_t
 * @retval HAL_OK 成功(含重复调用的幂等返回; 幂等时不清已锁存快照)
 */
hal_status_t hal_reset_init(void)
{
    ResetDrv_ConfigType cfg;
    uint32_t            i;          /* 计数用整型: 枚举仅表取值集合, 不做计数(MISRA) */
    uint16_t            mask = 0U;

    if (s_inited) {
        return HAL_OK;             /* 幂等, 不清已锁存快照 */
    }

    /* 句柄绑定 RCM/PCC/APC 寄存器实例 */
    ResetDrv_Init(&s_rst, RCM, PCC, APC);

    /* 默认配置: 外部复位滤波关 / 复位中断关 / 复位延时 514 LPO 周期 */
    ResetDrv_GetDefaultConfig(&cfg);
    ResetDrv_Configure(&s_rst, &cfg);

    /* 锁存: 逐一判读全部复位源, 记录位掩码 */
    for (i = 0U; i < (uint32_t)HAL_RESET_CAUSE_NUM; i++) {
        if (ResetDrv_IsResetCaused(&s_rst, (ResetDrv_SourceType)s_src_map[i])) {
            mask |= (uint16_t)(1U << (uint8_t)i);
        }
    }
    s_mask = mask;

    /* 主原因: 按优先级表取第一个置位源, 全无则 UNKNOWN */
    s_cause = HAL_RESET_CAUSE_UNKNOWN;
    for (i = 0U; i < (uint32_t)HAL_RESET_CAUSE_NUM; i++) {
        if ((mask & (uint16_t)(1U << (uint8_t)s_prio_order[i])) != 0U) {
            s_cause = s_prio_order[i];
            break;
        }
    }

    s_inited = true;
    return HAL_OK;
}

/**
 * @brief 获取本次复位主原因（init 锁存的快照值）
 * @return 主原因; 未 init 或未判读到任何源返回 HAL_RESET_CAUSE_UNKNOWN
 */
hal_reset_cause_t hal_reset_get_cause(void)
{
    return s_inited ? s_cause : HAL_RESET_CAUSE_UNKNOWN;
}

/**
 * @brief 查询某复位原因是否参与本次复位
 * @param [in] src 复位原因
 * @param [out] caused 输出: true=该源参与本次复位, false=未参与
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM src 越界或 caused 空指针
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 */
hal_status_t hal_reset_is_caused(hal_reset_cause_t src, bool *caused)
{
    if (caused == NULL) {
        return HAL_ERR_PARAM;
    }
    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (src >= HAL_RESET_CAUSE_NUM) {
        return HAL_ERR_PARAM;
    }

    *caused = (s_mask & (uint16_t)(1U << (uint8_t)src)) != 0U;
    return HAL_OK;
}

/**
 * @brief 复位原因 → 可读字符串
 * @param [in] src 复位原因
 * @return 静态字符串, 越界返回 "UNKNOWN"
 */
const char *hal_reset_cause_str(hal_reset_cause_t src)
{
    static const char *const names[HAL_RESET_CAUSE_NUM] = {
        "POR",          /* HAL_RESET_CAUSE_POR         */
        "LVR",          /* HAL_RESET_CAUSE_LVR         */
        "STDBY_EXIT",   /* HAL_RESET_CAUSE_STDBY_EXIT  */
        "PIN",          /* HAL_RESET_CAUSE_PIN         */
        "WDG",          /* HAL_RESET_CAUSE_WDG         */
        "LOCKUP",       /* HAL_RESET_CAUSE_LOCKUP      */
        "PLL_LOSS",     /* HAL_RESET_CAUSE_PLL_LOSS    */
        "CMUP",         /* HAL_RESET_CAUSE_CMUP        */
        "CMUF",         /* HAL_RESET_CAUSE_CMUF        */
        "CMUS",         /* HAL_RESET_CAUSE_CMUS        */
        "FCCU",         /* HAL_RESET_CAUSE_FCCU        */
        "SYS",          /* HAL_RESET_CAUSE_SYS         */
        "FLS_INITIAL",  /* HAL_RESET_CAUSE_FLS_INITIAL */
        "MDMAP"         /* HAL_RESET_CAUSE_MDMAP       */
    };

    return (src < HAL_RESET_CAUSE_NUM) ? names[src] : "UNKNOWN";
}

/**
 * @brief 清除硬件 sticky 位（本次快照保留, 下次复位诊断干净）
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 */
hal_status_t hal_reset_clear_cause(void)
{
    uint32_t i;     /* 计数用整型: 枚举仅表取值集合, 不做计数(MISRA) */

    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }

    /* 清硬件 sticky（快照保留）, 下次复位诊断干净 */
    for (i = 0U; i < (uint32_t)HAL_RESET_CAUSE_NUM; i++) {
        ResetDrv_ClrResetStickyFlag(&s_rst, (ResetDrv_SourceType)s_src_map[i]);
    }
    return HAL_OK;
}

/** @brief 整机软复位（触发后不复返） */
void hal_reset_system(void)
{
    NVIC_SystemReset();
}

/**
 * @brief 外设软复位（受限接口: 参数经映射表校验, 越界拒绝）
 * @param [in] mod 外设模块号 @ref hal_reset_module_t
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM mod 越界
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 */
hal_status_t hal_reset_module(hal_reset_module_t mod)
{
    if (!s_inited) {
        return HAL_ERR_NOT_INIT;
    }
    if (mod >= HAL_RESET_MOD_NUM) {
        return HAL_ERR_PARAM;
    }

    ResetDrv_SoftwareResetModule(&s_rst,
                                 (ResetDrv_SwResetModuleType)s_mod_map[mod]);
    return HAL_OK;
}
