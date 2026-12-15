/**
 * @file    hal_adc0_cvm014x.c
 * @brief   CVM014x ADC0 适配层 — 软件触发 + 主循环轮询(无 PDB/TRGMUX)
 * @author  binbina
 * @version V1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 建立修改记录，删除 raw 空指针的重复检查，由 hal_adc_read_raw 入口统一校验 |
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_adc.h"
#include "hal_clock.h"

#include "drivers/adc/adc_drv.h"
#include "drivers/cpu/cva/CVM014x.h"
#include "reg/adc_reg.h"

/**
 * ADC 实例号(0 = ADC0)
 */
#define ADC_INSTANCE        (0U)
/**
 * 软件触发固定使用第 0 个转换槽: 每次读之前改写它的 ADCH
 */
#define ADC_SLOT            (0U)

#define ADC_CONV_TIMEOUT    (100000U)

static AdcDrvType s_adc;   /**< ADC0 驱动对象 */
static uint8_t    s_ok;    /**< 是否已完成初始化 */

/**
 * @brief 物理通道号合法性判定
 * @param [in] phys 物理输入通道号
 * @return 1 = 合法, 0 = 非法
 */
static uint8_t adc_phys_valid(uint8_t phys)
{
    if (phys <= (uint8_t)ADCDRV_INCHN_EXT23) {
        return 1U;
    }
    if ((phys == (uint8_t)ADCDRV_INCHN_LPVBG) ||
        (phys == (uint8_t)ADCDRV_INCHN_VBG) ||
        (phys == (uint8_t)ADCDRV_INCHN_LDO_VOLT) ||
        (phys == (uint8_t)ADCDRV_INCHN_SELF_TEST_VOLTAGE)) {
        return 1U;
    }
    return 0U;
}

/**
 * @brief 初始化 ADC0: 12bit 单次转换 + 软件触发 + 全部转换槽关闭
 * @return @ref hal_status_t
 * @retval HAL_OK 成功(重复调用幂等返回)
 * @retval HAL_ERR_HARDWARE ADC0 时钟使能失败
 * @note 内部不再停车, 失败上抛由调用方(main)决定处理方式。
 */
hal_status_t hal_adc0_cvm014x_init(void)
{
    AdcDrv_InitParamsType init_par;
    AdcDrv_ConfigType adc_cfg;
    uint32_t freq;
    uint8_t i;

    if (s_ok != 0U) {
        return HAL_OK;   /* 幂等 */
    }

    /* ADC0 时钟: 源/分频由 cfg_clock.c 表决定(ADC = PLL/4 = 30M, 与官方例程一致), */
    if (hal_clock_enable(HAL_CLOCK_ADC0, &freq) != HAL_OK) {
        return HAL_ERR_HARDWARE;
    }

    init_par.adcNumber = (AdcDrv_InstanceNumber)ADC_INSTANCE;
    AdcDrv_Init(&s_adc, ADC0, SIM, &init_par);

    AdcDrv_GetDefaultConfig(&adc_cfg);
    adc_cfg.continuousMode = ADCDRV_ONESHOT;   /* 单次转换: 一次触发一次转换 */
    adc_cfg.avgEnable      = false;            /* 关硬件平均(软件触发下按需读) */
    adc_cfg.avgSamplesSel  = ADCDRV_AVERAGE_4;

    for (i = 0U; i < (uint8_t)ADCDRV_CHANNEL_NUM; i++) {
        adc_cfg.chnCfg[i].chnSel    = ADCDRV_INCHN_DISABLE;
        adc_cfg.chnCfg[i].intEnable = false;
    }

    /* 注: AdcDrv_Configure 内部会把 ADTRG 置 1 后再逐槽写 ADCH, */
    AdcDrv_Configure(&s_adc, &adc_cfg);

    AdcReg_SetSc2AdTrg(s_adc.adcReg, 0U);

    s_ok = 1U;
    return HAL_OK;
}

/**
 * @brief 读指定物理通道: 软件触发一次转换并轮询完成(阻塞)
 * @param [out] raw 12-bit 原始值(0..4095)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_ADC_CH_INVALID 物理通道号非法(含 0x1F 通道关闭)
 * @retval HAL_ERR_ADC_CONV_TIMEOUT 等待 COCO 置位超时(时钟/配置异常)
 * @note 阻塞时长 = 一次转换时间(微秒量级); 非可重入, 只允许主循环串行调用。
 */
hal_status_t hal_adc0_cvm014x_read_raw(uint8_t phys_ch, uint16_t *raw)
{
    uint32_t timeout;

    if (s_ok == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (adc_phys_valid(phys_ch) == 0U) {
        return HAL_ERR_ADC_CH_INVALID;
    }

    /* 1) 先读一次 R0 清 COCO: 否则下面第一轮轮询会立刻看到上一次转换遗留的 */
    (void)AdcDrv_GetRn(&s_adc, ADC_SLOT);

    /* 2) 写 SC0[ADCH] = 目标通道 —— ADTRG=0 时这次写入本身就是"启动转换" */
    AdcDrv_ConfigureChn(&s_adc, ADC_SLOT, (AdcDrv_InChnType)phys_ch);

    /* 3) 轮询转换完成标志 COCO0(带超时, 避免触发链路异常时死循环) */
    timeout = ADC_CONV_TIMEOUT;
    while ((AdcDrv_GetCocon(&s_adc, ADC_SLOT) == false) && (timeout > 0U)) {
        timeout--;
    }
    if (timeout == 0U) {
        return HAL_ERR_ADC_CONV_TIMEOUT;
    }

    /* 4) 读回结果 */
    *raw = AdcDrv_GetRn(&s_adc, ADC_SLOT);
    return HAL_OK;
}
