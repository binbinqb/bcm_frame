/**
 * @file rgb.c
 * @brief 通过 HAL 将 CAN1 按钮映射到 RGB 和 CAN0 状态
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 通过 HAL 将 CAN1 按钮映射到 RGB 和 CAN0 状态 |
 * | V1.1.0 | 2026-12-15 | Codex | 接入厂家 DbcComm 消息分发和 cantools 信号编解码 |
 * | V1.2.0 | 2026-12-15 | Codex | 业务层仅处理信号和发送策略，移出 DBC 路由 |
 * | V1.3.0 | 2026-12-15 | Codex | 使用独立矩阵接口，事件和周期共用最新灯态 |
 */
#include <stddef.h>
#include "rgb.h"
#include "hal_can.h"
#include "hal_dio.h"
#include "hal_port.h"
#include "dbc_routes.h"

static HalDio_HandleType leds[3];
static struct can0_led_status_t latest;
static bool have_readback;
static bool running;
static volatile uint32_t io_errors;
static volatile uint32_t tx_errors;

void on_can1_buttons_cmd(const struct can1_buttons_cmd_t *cmd)
{
    uint8_t pressed[3];
    bool high[3];
    uint8_t i;

    pressed[0] = cmd->btn1;
    pressed[1] = cmd->btn2;
    pressed[2] = cmd->btn3;
    for (i = 0U; i < 3U; i++) {
        if (hal_dio_write(leds[i], pressed[i] == 0U) != HAL_OK) {
            io_errors++;
            return;
        }
    }
    for (i = 0U; i < 3U; i++) {
        if (hal_dio_read(leds[i], &high[i]) != HAL_OK) {
            io_errors++;
            return;
        }
    }
    latest.red = high[0] ? 0U : 1U;
    latest.green = high[1] ? 0U : 1U;
    latest.blue = high[2] ? 0U : 1U;
    have_readback = true;
    if (running) {
        request_can0_led_status();
    }
}

static void confirmed(uint8_t ch, uint32_t id, uint32_t token, hal_status_t result)
{
    (void)token;
    if ((ch == CAN0_LED_STATUS_CHANNEL) && (id == CAN0_LED_STATUS_FRAME_ID)) {
        if (result != HAL_OK) {
            tx_errors++;
        }
    }
}

void fill_can0_led_status(struct can0_led_status_t *signals)
{
    if (have_readback) {
        *signals = latest;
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
    dbc_routes_init();
    running = true;
    return hal_can_start_all();
}

void rgb_poll(void)
{
    hal_can_poll_all();
    dbc_routes_poll();
}
