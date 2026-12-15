/**
 * @file main.c
 * @brief CVM0146 裸机验证。只响应带测试标识的 CAN 帧，串口问号查询状态。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 增加时基、UART2、ADC、双路 CAN、I2C 和 SPI 验证 |
 * | V1.1.0 | 2026-12-15 | binbina | 通过 CanIf 收发与启停，增加双路隔离和诊断入口计数 |
 * | V1.2.0 | 2026-12-15 | binbina | 集成 cantrcv 与 TJA1042 端口，启动前切两路收发器到 NORMAL |
 */
#include <stdio.h>
#include "hal_i2c.h"
#include "periph/cfg_spi.h"
#include "hal_cache.h"
#include "hal_dflash.h"
#include "drivers/cpu/cva/CVM014x.h"
#include "hal.h"
#include "hal_uart.h"
#include "hal_can.h"
#include "cantrcv.h"
#include "trcv_tja1042.h"
#include "canif.h"
#include "hal_adc.h"
#include "hal_systick.h"
#include "hal_port.h"
#include "hal_dio.h"

static uint32_t received[2];
static uint32_t confirmed[2];
static uint32_t errors[2];
static uint32_t diag_rx[2];
static int start_rc;
static int trcv_rc;
static int can_rc;
static uint32_t serial_fail;

static void tx_done(canif_pdu_id_t id, hal_status_t rc)
{
    canif_tx_info_t info;

    if ((CanIf_GetTxInfo(id, &info) == HAL_OK) && (info.controller < 2U)) {
        if (rc == HAL_OK) {
            confirmed[info.controller]++;
        } else {
            errors[info.controller]++;
        }
    }
}

static void receive(canif_pdu_id_t id, const uint8_t *data, uint8_t len, uint32_t at)
{
    static const uint8_t echo[] = {10U, 11U, 0U, 0U, 2U, 9U};
    uint8_t reply[8];
    uint8_t i;
    uint8_t ch = (id < 2U) ? 1U : 0U;
    canif_pdu_mode_t mode;

    (void)at;
    if ((id == 2U) || (id == 3U)) {
        diag_rx[id - 2U]++;
        return;
    }
    if ((id >= sizeof(echo)) || (len != sizeof(reply)) || (data[0] != 0xA5U) || (data[1] != ch)) {
        return;
    }
    received[ch]++;
    if ((CanIf_GetPduMode(ch, &mode) == HAL_OK) && (mode == CANIF_RX_ONLY)) {
        return;
    }
    for (i = 0U; i < len; i++) {
        reply[i] = data[i];
    }
    reply[0] = 0x5AU;
    if (CanIf_Transmit(echo[id], reply, len) != HAL_OK) {
        errors[ch]++;
    }
}

static hal_status_t start_trcv(void)
{
    Mode_Result rc;
    uint8_t i;

    for (i = 0U; i < MODE_NET_COUNT; i++) {
        rc = CanTrcv_Init(i, TrcvTja1042_Port());
        if (rc != MODE_OK) {
            return HAL_ERR_PARAM;
        }
        rc = CanTrcv_SetMode(i, TRCV_NORMAL);
        if (rc != MODE_OK) {
            return HAL_ERR_HARDWARE;
        }
    }
    return HAL_OK;
}

static hal_status_t start_can(void)
{
    hal_status_t rc = CanIf_Init();

    if (rc == HAL_OK) {
        rc = CanIf_RegisterRxLink(CANIF_LINK_IF, receive);
    }
    if (rc == HAL_OK) {
        rc = CanIf_RegisterRxLink(CANIF_LINK_TP, receive);
    }
    if (rc == HAL_OK) {
        rc = CanIf_RegisterTxConfirm(CANIF_LINK_IF, tx_done);
    }
    if (rc == HAL_OK) {
        rc = CanIf_SetControllerMode(0U, CANIF_STARTED);
    }
    if (rc == HAL_OK) {
        rc = CanIf_SetControllerMode(1U, CANIF_STARTED);
    }
    return rc;
}

static void command(uint8_t byte)
{
    hal_status_t rc;

    switch (byte) {
    case 'o':
        rc = CanIf_SetPduMode(0U, CANIF_OFFLINE);
        break;
    case 'r':
        rc = CanIf_SetPduMode(0U, CANIF_RX_ONLY);
        break;
    case 'n':
        rc = CanIf_SetPduMode(0U, CANIF_ONLINE);
        break;
    case 's':
        rc = CanIf_SetControllerMode(0U, CANIF_STOPPED);
        break;
    case 'g':
        rc = CanIf_SetControllerMode(0U, CANIF_STARTED);
        break;
    default:
        return;
    }
    if (rc != HAL_OK) {
        errors[0]++;
    }
}

static void report(void)
{
    const hal_boot_info_t *info = Hal_BootInfo();
    uint16_t pot0 = 0U;
    uint16_t pot1 = 0U;
    int a = hal_adc_read_raw(0U, 12U, &pot0);
    int b = hal_adc_read_raw(1U, 2U, &pot1);
    bool key = false;
    int dio = hal_dio_read(hal_port_find("BTN1"), &key);
    /* AT24C128 只做当前地址读取，不发送写命令。 */
    uint8_t bytes[32];
    const uint8_t query[2] = {0x8FU, 0xFFU};
    uint8_t response[2] = {0U, 0U};
    int i2c = hal_i2c_read(&hal_i2c0, 0x50U, bytes, sizeof(bytes));
    int spi = hal_spi_transfer(&hal_spi1, query, response, 2U);
    int repeat = hal_spi_init(&hal_spi1, &cfg_spi_channels[0].cfg);
    int bad = hal_i2c_read(&hal_i2c0, 0x80U, bytes, 1U);
    int speed = hal_i2c_set_baudrate(&hal_i2c0, 0U);
    char line[448];
    hal_can_diag_t d0;
    hal_can_diag_t d1;
    canif_stats_t stats;
    const CanTrcv_Status *trcv0;
    const CanTrcv_Status *trcv1;
    CanIf_GetStats(&stats);
    trcv0 = CanTrcv_GetStatus(0U);
    trcv1 = CanTrcv_GetStatus(1U);
    hal_can_get_diag(&hal_can0, &d0);
    hal_can_get_diag(&hal_can1, &d1);
    int len = snprintf(line, sizeof(line),
        "EVK ms=%lu hz=%lu start=%d tick=%u cmu=%u deg=%u pins=%u dio=%d,%u "
        "adc=%d,%u,%d,%u can=%d trcv=%d,%u,%u c0=%lu,%lu,%lu c1=%lu,%lu,%lu uartfail=%lu i2c=%d spi=%d,%u guard=%d,%d,%d cache=%u df=%lu "
        "tp=%lu,%lu reject=%lu,%lu,%lu,%lu lost=%lu,%lu run=%u,%u\r\n",
        (unsigned long)hal_systick_ms(), (unsigned long)info->core_clk_hz,
        start_rc, info->tick_ok, info->cmu_ok, info->degraded, (unsigned)hal_port_count(),
        dio, (unsigned)key, a, pot0, b, pot1, can_rc,
        trcv_rc, (unsigned)((trcv0 != NULL) ? trcv0->commanded : TRCV_UNKNOWN),
        (unsigned)((trcv1 != NULL) ? trcv1->commanded : TRCV_UNKNOWN),
        (unsigned long)received[0], (unsigned long)confirmed[0], (unsigned long)errors[0],
        (unsigned long)received[1], (unsigned long)confirmed[1], (unsigned long)errors[1],
        (unsigned long)serial_fail, i2c, spi, response[1], repeat, bad, speed,
        (unsigned)hal_cache_is_enabled(), (unsigned long)hal_dflash_size(),
        (unsigned long)diag_rx[0], (unsigned long)diag_rx[1],
        (unsigned long)d0.rx_unmatched_count, (unsigned long)d1.rx_unmatched_count,
        (unsigned long)stats.rx_bad_dlc, (unsigned long)stats.rx_offline,
        (unsigned long)d0.rx_drop_count, (unsigned long)d1.rx_drop_count,
        (unsigned)hal_can_is_started(&hal_can0), (unsigned)hal_can_is_started(&hal_can1));
    if ((len <= 0) || ((size_t)len >= sizeof(line)) ||
        (hal_uart_write(&hal_uart2, (const uint8_t *)line, (uint32_t)len, NULL) != HAL_OK)) {
        serial_fail++;
    }
}

int main(void)
{
    uint8_t byte;
    uint32_t n;

    __enable_irq();
    if ((Hal_EarlyInit() != HAL_OK) || (Hal_Init() != HAL_OK)) {
        for (;;) {
            /* 基础外设不可用，保留故障现场。 */
        }
    }
    start_rc = Hal_Start();
    trcv_rc = (start_rc == HAL_OK) ? start_trcv() : HAL_ERR_NOT_READY;
    can_rc = ((start_rc == HAL_OK) && (trcv_rc == HAL_OK)) ? start_can() : HAL_ERR_NOT_READY;
    report();
    for (;;) {
        if ((start_rc == HAL_OK) && (can_rc == HAL_OK)) {
            hal_can_poll_all();
            CanIf_MainFunction();
        }
        if ((hal_uart_read(&hal_uart2, &byte, 1U, &n) == HAL_OK) &&
            (n == 1U)) {
            if (byte == (uint8_t)'?') {
                report();
            } else if (can_rc == HAL_OK) {
                command(byte);
            }
        }
    }
}
