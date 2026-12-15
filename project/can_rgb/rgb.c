/**
 * @file rgb.c
 * @brief 通过 HAL 将 CAN1 按钮映射到 RGB 和 CAN0 状态
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 通过 HAL 将 CAN1 按钮映射到 RGB 和 CAN0 状态 |
 */
#include <stddef.h>
#include "rgb.h"
#include "hal_can.h"
#include "hal_dio.h"
#include "hal_port.h"
#include "rgb_ids.h"

static HalDio_HandleType leds[3];
static uint8_t latest;
static bool pending;
static bool sending;
static volatile uint32_t io_errors;
static volatile uint32_t tx_errors;
static volatile uint32_t merged;

static void buttons(const hal_can_rx_event_t *event)
{
    uint8_t i;

    if ((event->controller != 1U) || (event->frame.id_type != HAL_CAN_ID_EXT) ||
        (event->frame.id != BUTTON_ID) || (event->frame.dlc != 8U)) {
        return;
    }
    if (pending) {
        merged++;
    }
    pending = false;
    for (i = 0U; i < 3U; i++) {
        bool high = (event->frame.data[0] & (1U << i)) == 0U;
        if (hal_dio_write(leds[i], high) != HAL_OK) {
            io_errors++;
            return;
        }
    }
    latest = 0U;
    for (i = 0U; i < 3U; i++) {
        bool high;
        if (hal_dio_read(leds[i], &high) != HAL_OK) {
            io_errors++;
            return;
        }
        if (!high) {
            latest |= (uint8_t)(1U << i);
        }
    }
    pending = true;
}

static void confirmed(uint8_t ch, uint32_t id, uint32_t token, hal_status_t result)
{
    (void)token;
    if ((ch == 0U) && (id == STATUS_ID)) {
        sending = false;
        if (result != HAL_OK) {
            tx_errors++;
        }
    }
}

static void report(void)
{
    hal_can_frame_t frame = { .id = STATUS_ID, .id_type = HAL_CAN_ID_EXT, .dlc = 8U };
    hal_status_t rc;

    frame.data[0] = latest;
    rc = hal_can_send(&hal_can0, &frame);
    if (rc == HAL_OK) {
        sending = true;
        pending = false;
    } else if (rc != HAL_ERR_CAN_TX_FULL) {
        tx_errors++;
        pending = false;
    } else {
        /* 邮箱忙时仅保留最新状态。 */
    }
}

hal_status_t rgb_start(void)
{
    static const char * const names[] = {"LED_R", "LED_G", "LED_B"};
    uint8_t i;

    for (i = 0U; i < 3U; i++) {
        leds[i] = hal_port_find(names[i]);
        if ((leds[i] == NULL) || (hal_dio_write(leds[i], true) != HAL_OK)) {
            return HAL_ERR_HARDWARE;
        }
    }
    if (hal_can_set_tx_confirm(confirmed) != HAL_OK) {
        return HAL_ERR_BUSY;
    }
    hal_can_set_rx_callback(&hal_can1, buttons);
    return hal_can_start_all();
}

void rgb_poll(void)
{
    hal_can_poll_all();
    if (pending && (!sending)) {
        report();
    }
}
