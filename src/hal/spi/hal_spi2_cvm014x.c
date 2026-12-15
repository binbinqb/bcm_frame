/**
 * @file hal_spi2_cvm014x.c
 * @brief SPI 主机阻塞传输。每发一帧读取一次 RX FIFO，结束时释放片选。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V2.0.0 | 2026-12-15 | binbina | 拒绝重复初始化与非法模式，收发共用时间和轮询上限 |
 * | V2.0.1 | 2026-12-15 | binbina | 删除 spi_cfg_to_sdk 对 pcs 的重复检查，参数校验由 init 入口单点负责 |
 * | V2.0.2 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_spi.h"
#include "hal_clock.h"
#include "hal_systick.h"

#include "drivers/spi/spi_drv.h"
#include "drivers/cpu/cva/CVM014x.h"

/* 一次事务共用轮询上限。时基停滞时仍能退出，次数不换算为毫秒。 */
#define SPI_POLL_LIMIT (16000000UL)

static SpiDrvType  s_drv;            /* SDK 驱动对象(绑定 SPI2 寄存器) */

/**
 * @brief hal_spi_cfg_t → SDK SpiDrv_InitCfgType 参数转换
 * @param [in] cfg 通用配置(CPOL/CPHA/PCS/帧宽/波特率...)，调用方已校验取值范围
 * @param [in] bus_clock 总线时钟(Hz)
 * @param [out] pSdkCfg SDK 配置结构(先填默认值再覆盖)
 */
static void spi_cfg_to_sdk(const hal_spi_cfg_t *cfg,
                          uint32_t bus_clock,
                          SpiDrv_InitCfgType *pSdkCfg)
{
    SpiDrv_PcsSelType      pcs;
    SpiDrv_ClockPhaseType  cpha;
    SpiDrv_ClockPolarityType cpol;
    SpiDrv_ShiftFirstBitType first_bit;
    SpiDrv_PcsPolarityType pcs_pol;

    pcs      = (SpiDrv_PcsSelType)cfg->pcs;
    cpha     = (cfg->mode & 0x01U) ? SPIDRV_CLK_PHASE_DATA_SAMPLE_ON_TRAILING_EDGE
                                    : SPIDRV_CLK_PHASE_DATA_SAMPLE_ON_LEADING_EDGE;
    cpol     = (cfg->mode & 0x02U) ? SPIDRV_CLK_POLARITY_IDLE_IN_HIGH
                                    : SPIDRV_CLK_POLARITY_IDLE_IN_LOW;
    first_bit = (cfg->bit_order == HAL_SPI_BIT_ORDER_LSB_FIRST)
                    ? SPIDRV_SHIFT_FIRST_BIT_LSB : SPIDRV_SHIFT_FIRST_BIT_MSB;
    pcs_pol  = (cfg->cs_polarity == HAL_SPI_CS_ACTIVE_HIGH)
                   ? SPIDRV_PCS_POLARITY_ACTIVE_HIGH
                   : SPIDRV_PCS_POLARITY_ACTIVE_LOW;

    (void)SpiDrv_GetDefaultConfig(pSdkCfg);
    pSdkCfg->basicParameters.busClockFreq       = bus_clock;
    pSdkCfg->basicParameters.baudRate          = cfg->baudrate;
    pSdkCfg->basicParameters.isMasterNode      = true;
    pSdkCfg->basicParameters.clockPhase        = cpha;
    pSdkCfg->basicParameters.clockPolarity     = cpol;
    pSdkCfg->basicParameters.pcsSelection       = pcs;
    pSdkCfg->basicParameters.pcsPolarity       = pcs_pol;
    pSdkCfg->basicParameters.dataShiftFirstBit = first_bit;
    pSdkCfg->basicParameters.frameBitSize       = (uint16_t)cfg->frame_bits;

    /* extendParameters: 全双工标准引脚(SIN in / SOUT out), 默认延时 */
    pSdkCfg->extendParameters.duplexType = SPIDRV_DUPLEX_FULL_DUPLEX;
    pSdkCfg->extendParameters.pinCfg      = SPIDRV_PIN_CFG_SIN_IN_SOUT_OUT;
    pSdkCfg->extendParameters.outCfg       = SPIDRV_OUTCFG_IN_OLD_VALUE;
    /* 延时保持 GetDefaultConfig 默认值(如 10), 可后续按需调 */

    /* extendFeatures: 轮询模式禁用所有特性 */
    pSdkCfg->extendFeatures.dmaTxEn        = false;
    pSdkCfg->extendFeatures.dmaRxEn        = false;
    pSdkCfg->extendFeatures.noStallEn      = false;
    pSdkCfg->extendFeatures.circularFifoEn = false;
    pSdkCfg->extendFeatures.byteSwapEn     = false;
    pSdkCfg->extendFeatures.slaveAutoPcsEn = false;
    pSdkCfg->extendFeatures.dbgEn          = false;
    pSdkCfg->extendFeatures.stopEn         = false;
    pSdkCfg->extendFeatures.rxMaskEn       = false;
    pSdkCfg->extendFeatures.txMaskEn       = false;
}

/** @brief 等待 TX FIFO 有空间(带 systick 超时) */
static bool wait_fifo(uint32_t start_ms, uint32_t *remaining, bool receive)
{
    while ((*remaining > 0U) && !hal_systick_elapsed(start_ms, HAL_SPI_TIMEOUT_MS)) {
        (*remaining)--;
        if (receive) {
            if (!SpiReg_GetRxFifoEmptyState(s_drv.reg)) {
                return true;
            }
        } else if (SpiReg_GetTxFifoCounter(s_drv.reg) < SPIDRV_TX_FIFO_SIZE) {
            return true;
        } else {
            /* TX FIFO 已满。 */
        }
    }
    return false;
}

/**
 * @brief 释放 CS(CONT=false 写 TCR)
 * @details 传输异常或正常收尾均调用, 防止从设备锁死在 CS 拉低状态。
 * @param tcr 当前 TCR 值(读出后经本函数改写)
 */
static void release_cs(uint32_t tcr)
{
    SpiDrv_SetContinuousTransfer(&tcr, false);
    SpiReg_SetTcr(s_drv.reg, tcr);
}

/* API 实现 */

/**
 * @brief 初始化 SPI2(Master, 全双工, 轮询模式)
 * @param [in] self SPI2 实例对象
 * @param [in] cfg 配置(帧宽/波特率/CPOL/CPHA/PCS...)
 * @return @ref hal_status_t
 * @retval HAL_OK 成功，重复调用返回 HAL_ERR_ALREADY_INIT
 * @retval HAL_ERR_PARAM 配置非法(帧宽/波特率/PCS)
 * @retval HAL_ERR_HARDWARE 时钟使能失败
 */
static hal_status_t spi2_init(hal_spi_t *self, const hal_spi_cfg_t *cfg)
{
    SpiDrv_InitCfgType sdk_cfg;
    uint32_t bus_clock;

    if (self->initialized != 0U) {
        return HAL_ERR_ALREADY_INIT;
    }
    if (cfg == NULL) {
        return HAL_ERR_PARAM;
    }
    if ((cfg->frame_bits != HAL_SPI_FRAME_8BIT) &&
        (cfg->frame_bits != HAL_SPI_FRAME_16BIT) &&
        (cfg->frame_bits != HAL_SPI_FRAME_32BIT)) {
        return HAL_ERR_PARAM;
    }
    if ((cfg->baudrate == 0U) || (cfg->pcs > 3U) ||
        ((uint32_t)cfg->mode > (uint32_t)HAL_SPI_MODE_3) ||
        ((uint32_t)cfg->bit_order > (uint32_t)HAL_SPI_BIT_ORDER_LSB_FIRST) ||
        ((uint32_t)cfg->cs_polarity > (uint32_t)HAL_SPI_CS_ACTIVE_HIGH)) {
        return HAL_ERR_PARAM;
    }

    /* SPI 时钟使能(源/分频由 cfg_clock.c 决定: PLL_DIV2 = 60M) */
    if (hal_clock_enable(HAL_CLOCK_SPI2, &bus_clock) != HAL_OK) {
        return HAL_ERR_HARDWARE;
    }

    /* 初始化驱动对象: 绑定 SPI2 寄存器基地址 */
    SpiDrv_Init(&s_drv, SPI2);

    /* cfg → SDK 配置结构 */
    spi_cfg_to_sdk(cfg, bus_clock, &sdk_cfg);

    /* SetConfig 内部: disable → 复位 FIFO → 设节点模式/PCS 极性 */
    SpiDrv_SetConfig(&s_drv, &sdk_cfg);

    self->initialized = 1U;
    self->baudrate    = cfg->baudrate;
    self->frame_bits  = (uint8_t)cfg->frame_bits;
    return HAL_OK;
}

/** @brief 反初始化 SPI2, 释放驱动(未初始化时幂等返回) */
static hal_status_t spi2_deinit(hal_spi_t *self)
{
    if (self->initialized == 0U) {
        return HAL_OK;
    }
    SpiDrv_DeInit(&s_drv);
    self->initialized = 0U;
    return HAL_OK;
}

/**
 * @brief 全双工阻塞收发: 每写一帧必收一帧
 * @param [in] self SPI2 实例对象
 * @param [in] tx 发送缓冲(按帧宽取 1/2/4 字节)
 * @param [out] rx 接收缓冲(与 tx 同长)
 * @param [in] len 帧数(1~HAL_SPI_MAX_LEN)
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_TIMEOUT
 */
static hal_status_t spi2_transfer(hal_spi_t *self, const void *tx, void *rx, uint32_t len)
{
    uint32_t tcr;
    uint32_t start_ms;
    uint32_t remaining = SPI_POLL_LIMIT;
    uint32_t i;
    uint8_t  frame_bytes;

    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((len == 0U) || (len > HAL_SPI_MAX_LEN)) {
        return HAL_ERR_PARAM;
    }
    if ((tx == NULL) || (rx == NULL)) {
        return HAL_ERR_PARAM;
    }

    start_ms    = hal_systick_ms();
    frame_bytes = (uint8_t)(self->frame_bits / 8U);   /* 8→1, 16→2, 32→4 */

    /* CONT=true 连续传输(CS 保持), CONTC=0 起始命令 */
    tcr = SpiDrv_GetTcr(&s_drv);
    SpiDrv_SetContinuousCmd(&tcr, 0U);
    SpiDrv_SetContinuousTransfer(&tcr, true);
    SpiReg_SetTcr(s_drv.reg, tcr);

    for (i = 0U; i < len; i++) {
        uint32_t tx_word;
        uint32_t rx_word;

        if (!wait_fifo(start_ms, &remaining, false)) {
            self->diag.timeout_count++;
            self->diag.last_error = HAL_ERR_TIMEOUT;
            release_cs(tcr);
            return HAL_ERR_TIMEOUT;
        }

        /* 按帧宽取发送数据 */
        if (frame_bytes == 1U) {
            tx_word = ((const uint8_t *)tx)[i];
        } else if (frame_bytes == 2U) {
            tx_word = ((const uint16_t *)tx)[i];
        } else {
            tx_word = ((const uint32_t *)tx)[i];
        }
        SpiReg_SetTxFifoData(s_drv.reg, tx_word);

        /* 全双工: 发一帧必收一帧 */
        if (!wait_fifo(start_ms, &remaining, true)) {
            self->diag.timeout_count++;
            self->diag.last_error = HAL_ERR_TIMEOUT;
            release_cs(tcr);
            return HAL_ERR_TIMEOUT;
        }

        rx_word = SpiReg_GetRxFiFoData(s_drv.reg);
        if (frame_bytes == 1U) {
            ((uint8_t *)rx)[i] = (uint8_t)(rx_word & 0xFFU);
        } else if (frame_bytes == 2U) {
            ((uint16_t *)rx)[i] = (uint16_t)(rx_word & 0xFFFFU);
        } else {
            ((uint32_t *)rx)[i] = rx_word;
        }
    }

    release_cs(tcr);

    self->diag.tx_count++;
    self->diag.rx_count++;
    return HAL_OK;
}

/**
 * @brief 只发(全双工硬件决定了发一帧必收一帧, 接收侧读丢弃)
 * @param [in] self SPI2 实例对象
 * @param [in] tx 发送缓冲
 * @param [in] len 帧数
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_TIMEOUT
 */
static hal_status_t spi2_write(hal_spi_t *self, const void *tx, uint32_t len)
{
    uint32_t tcr;
    uint32_t start_ms;
    uint32_t remaining = SPI_POLL_LIMIT;
    uint32_t i;
    uint8_t  frame_bytes;

    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((tx == NULL) || (len == 0U) || (len > HAL_SPI_MAX_LEN)) {
        return HAL_ERR_PARAM;
    }

    start_ms    = hal_systick_ms();
    frame_bytes = (uint8_t)(self->frame_bits / 8U);

    tcr = SpiDrv_GetTcr(&s_drv);
    SpiDrv_SetContinuousCmd(&tcr, 0U);
    SpiDrv_SetContinuousTransfer(&tcr, true);
    SpiReg_SetTcr(s_drv.reg, tcr);

    for (i = 0U; i < len; i++) {
        uint32_t tx_word;
        uint32_t rx_discard;

        if (!wait_fifo(start_ms, &remaining, false)) {
            self->diag.timeout_count++;
            self->diag.last_error = HAL_ERR_TIMEOUT;
            release_cs(tcr);
            return HAL_ERR_TIMEOUT;
        }

        if (frame_bytes == 1U) {
            tx_word = ((const uint8_t *)tx)[i];
        } else if (frame_bytes == 2U) {
            tx_word = ((const uint16_t *)tx)[i];
        } else {
            tx_word = ((const uint32_t *)tx)[i];
        }
        SpiReg_SetTxFifoData(s_drv.reg, tx_word);

        /* 全双工硬件: 发一帧必收一帧, 读取丢弃 */
        if (!wait_fifo(start_ms, &remaining, true)) {
            self->diag.timeout_count++;
            self->diag.last_error = HAL_ERR_TIMEOUT;
            release_cs(tcr);
            return HAL_ERR_TIMEOUT;
        }
        rx_discard = SpiReg_GetRxFiFoData(s_drv.reg);
        (void)rx_discard;   /* 静默丢弃, 避免 MISRA 未使用告警 */
    }

    release_cs(tcr);

    self->diag.tx_count++;
    return HAL_OK;
}

/**
 * @brief 只收: 发哑数据 HAL_SPI_DUMMY_DATA 产生时钟, 从设备在时钟驱动下输出
 * @param [in] self SPI2 实例对象
 * @param [out] rx 接收缓冲
 * @param [in] len 帧数
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_TIMEOUT
 */
static hal_status_t spi2_read(hal_spi_t *self, void *rx, uint32_t len)
{
    uint32_t tcr;
    uint32_t start_ms;
    uint32_t remaining = SPI_POLL_LIMIT;
    uint32_t i;
    uint8_t  frame_bytes;

    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((rx == NULL) || (len == 0U) || (len > HAL_SPI_MAX_LEN)) {
        return HAL_ERR_PARAM;
    }

    start_ms    = hal_systick_ms();
    frame_bytes = (uint8_t)(self->frame_bits / 8U);

    tcr = SpiDrv_GetTcr(&s_drv);
    SpiDrv_SetContinuousCmd(&tcr, 0U);
    SpiDrv_SetContinuousTransfer(&tcr, true);
    SpiReg_SetTcr(s_drv.reg, tcr);

    for (i = 0U; i < len; i++) {
        uint32_t rx_word;

        if (!wait_fifo(start_ms, &remaining, false)) {
            self->diag.timeout_count++;
            self->diag.last_error = HAL_ERR_TIMEOUT;
            release_cs(tcr);
            return HAL_ERR_TIMEOUT;
        }

        /* 发哑数据产生时钟(从设备在时钟驱动下输出数据) */
        SpiReg_SetTxFifoData(s_drv.reg, HAL_SPI_DUMMY_DATA);

        if (!wait_fifo(start_ms, &remaining, true)) {
            self->diag.timeout_count++;
            self->diag.last_error = HAL_ERR_TIMEOUT;
            release_cs(tcr);
            return HAL_ERR_TIMEOUT;
        }

        rx_word = SpiReg_GetRxFiFoData(s_drv.reg);
        if (frame_bytes == 1U) {
            ((uint8_t *)rx)[i] = (uint8_t)(rx_word & 0xFFU);
        } else if (frame_bytes == 2U) {
            ((uint16_t *)rx)[i] = (uint16_t)(rx_word & 0xFFFFU);
        } else {
            ((uint32_t *)rx)[i] = rx_word;
        }
    }

    release_cs(tcr);

    self->diag.rx_count++;
    return HAL_OK;
}

/** @brief 查询当前波特率 */
static uint32_t spi2_get_baudrate(hal_spi_t *self)
{
    return self->baudrate;
}

/** @brief 导出诊断计数快照(收发/超时/last_error) */
static void spi2_get_diag(hal_spi_t *self, hal_spi_diag_t *diag)
{
    if (diag != NULL) {
        *diag = self->diag;
    }
}

/* SPI2 通道实例 */
static const hal_spi_ops_t hal_spi2_ops = {
    .init         = spi2_init,
    .deinit       = spi2_deinit,
    .transfer     = spi2_transfer,
    .write        = spi2_write,
    .read         = spi2_read,
    .get_baudrate = spi2_get_baudrate,
    .get_diag     = spi2_get_diag,
};

hal_spi_t hal_spi2 = {
    .obj         = { .name = "SPI2", .instance = 2U },
    .ops         = &hal_spi2_ops,
    .initialized = 0U,
    .baudrate    = 0U,
    .frame_bits  = 0U,
    .diag        = { 0U, 0U, 0U, 0U, HAL_OK },
};
