/**
 * @file hal_uart2_cvm014x.c
 * @brief UART 中断入环，任务读取或分发回调。
 * @author  binbina
 * @version V1.0.3
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | 1.0.1 | 2026-10-26 | binbina | 修 H02：满队列由"丢最旧"(ISR 改 r_ptr, 破坏 lwrb SPSC)改为"丢新 + 计数"，去掉 ring_push 的临界区；修 H04：init 改为先发布 initialized、清掉已落进 FIFO 的字节，最后才开中断源与 NVIC，消除 ISR 撞未初始化窗口 |
 * | V1.0.2 | 2026-12-15 | binbina | 限制中断搬运次数及 poll 消费量，保留下轮接收通知 |
 * @ingroup hal_uart
 * | V1.0.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_uart.h"
#include "hal_clock.h"
#include "hal_irq.h"
#include "lwrb.h"
#include "drivers/uart/uart_drv.h"
#include "drivers/cpu/cva/CVM014x.h"

#define UART_RX_RING_SIZE   (256U)      /**< 接收环形缓冲大小(字节) */
#define UART_TX_TIMEOUT     (1000000U)  /**< 发送超时计数(循环计数) */

static UartDrvType               s_drv;                    /**< SDK 驱动句柄 */
static uint8_t                   s_rx_buf[UART_RX_RING_SIZE + 1U]; /**< lwrb 需多 1 字节 */
/* ISR 只写，任务只读。环满丢新，禁止生产者推进读指针。 */
static lwrb_t                    s_rx_ring;                /**< 接收环形缓冲 */
static volatile uint8_t          s_rx_pending;             /**< ISR 置位, poll 清零 */
static hal_uart_rx_callback_t    s_rx_cb;                  /**< 接收回调 */

/* 波特率白名单校验 */
static bool baud_is_valid(hal_uart_baud_t baud)
{
    switch (baud) {
    case HAL_UART_BAUD_300:
    case HAL_UART_BAUD_1200:
    case HAL_UART_BAUD_2400:
    case HAL_UART_BAUD_4800:
    case HAL_UART_BAUD_9600:
    case HAL_UART_BAUD_115200:
    case HAL_UART_BAUD_230400:
    case HAL_UART_BAUD_460800:
    case HAL_UART_BAUD_921600:
        return true;
    default:
        return false;
    }
}

static void ring_push(uint8_t data)
{
    if (lwrb_write(&s_rx_ring, &data, 1U) == 0U) {
        hal_uart2.diag.rx_ovf_count++;   /* 队列满: 丢弃本字节 */
    }
    s_rx_pending = 1U;
}

static void uart_drain_hw(void)
{
    uint16_t raw;
    uint32_t remaining = UART_RX_RING_SIZE;

    /* 单次最多搬一环，持续输入时给其他中断留出执行机会。 */
    while ((remaining > 0U) && UartDrv_GetStatus(&s_drv, UARTDRV_STATUS_RDRF)) {
        remaining--;
        raw = UartDrv_RxData(&s_drv);
        if (raw != UARTDRV_READ_DATA_INVALID) {
            ring_push((uint8_t)(raw & 0xFFU));
        } else {
            hal_uart2.diag.rx_err_count++;
        }
    }
}

void UART2_RxTx_Handler(void)
{
    if (hal_uart2.initialized == 0U) {
        return;   /* 未初始化, 忽略可能的中断 */
    }

    uart_drain_hw();
}

/* 使能并查询 UART2 时钟频率 */
static uint32_t bus_clock(void)
{
    uint32_t freq = 0U;

    if (hal_clock_enable(HAL_CLOCK_UART2, &freq) != HAL_OK) {
        return 0U;
    }
    return freq;
}

static hal_status_t uart_init(hal_uart_t *self, const hal_uart_cfg_t *cfg)
{
    UartDrv_InitCfgType uartInitCfg;
    uint32_t freq;

    if (self->initialized != 0U) {
        return HAL_ERR_ALREADY_INIT;   /* 已初始化, 不重复配置 */
    }
    if (cfg == NULL) {
        return HAL_ERR_PARAM;
    }
    /* 校验暂未实现的配置, 不静默忽略 */
    if (cfg->rx_mode != HAL_UART_RX_MODE_INTERRUPT) {
        return HAL_ERR_PARAM;
    }
    if (cfg->flow != HAL_UART_FLOW_NONE) {
        return HAL_ERR_NOT_SUPPORTED;   /* RTS/CTS 预留 */
    }
    if (!baud_is_valid(cfg->baud)) {
        return HAL_ERR_PARAM;   /* 非法波特率 */
    }

    /* 只清私有状态与静态上下文, 不清 obj/ops 冻结成员 */
    self->initialized         = 0U;
    self->diag.rx_err_count   = 0U;
    self->diag.rx_ovf_count   = 0U;
    self->diag.last_error     = HAL_OK;
    s_rx_pending              = 0U;
    s_rx_cb                   = NULL;

    if (lwrb_init(&s_rx_ring, s_rx_buf, sizeof(s_rx_buf)) == 0U) {
        return HAL_ERR_HARDWARE;
    }

    freq = bus_clock();
    if (freq == 0U) {
        return HAL_ERR_HARDWARE;   /* 时钟查询失败 */
    }

    UartDrv_Init(&s_drv, UART2);
    UartDrv_GetDefaultConfig(&uartInitCfg);
    uartInitCfg.basicParameters.baudRate = (uint32_t)cfg->baud;
    uartInitCfg.basicParameters.busClockFreq = freq;
    if (cfg->lin != 0U) {
        uartInitCfg.extendFeatures.cosplayer = UARTDRV_COSPLAY_LIN;
    }
    UartDrv_SetConfig(&s_drv, &uartInitCfg);

    UartDrv_SetTxWater(&s_drv, 0U);
    UartDrv_SetRxWater(&s_drv, 0U);
    UartDrv_EnableModule(&s_drv, true);

    /* 发布状态后搬走已到字节，最后开放中断，避免首包滞留。 */
    self->initialized = 1U;
    uart_drain_hw();
    UartDrv_SetInterruptReq(&s_drv, UARTDRV_ISR_SRC_RX_FULL, true);
    hal_irq_clear_pending((uint16_t)UART2_RxTx_IRQn);
    hal_irq_enable((uint16_t)UART2_RxTx_IRQn);

    return HAL_OK;
}

static hal_status_t uart_deinit(hal_uart_t *self)
{
    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    hal_irq_disable((uint16_t)UART2_RxTx_IRQn);
    UartDrv_DeInit(&s_drv);   /* 关闭硬件内部中断源 */
    (void)lwrb_reset(&s_rx_ring);
    s_rx_cb       = NULL;
    s_rx_pending  = 0U;
    self->initialized = 0U;
    return HAL_OK;
}

/* 发送: 轮询 TDRE, 带超时; 超时返回 HAL_ERR_TIMEOUT 且 written 记已写字节数 */
static hal_status_t uart_write(hal_uart_t *self, const uint8_t *data,
                               uint32_t len, uint32_t *written)
{
    uint32_t i;
    uint32_t done = 0U;

    if (written != NULL) {
        *written = 0U;
    }
    if (data == NULL) {
        return HAL_ERR_PARAM;
    }
    if (len == 0U) {
        return HAL_OK;   /* 空发送, 无操作 */
    }
    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }

    for (i = 0U; i < len; i++) {
        uint32_t timeout = UART_TX_TIMEOUT;

        while (!UartDrv_GetStatus(&s_drv, UARTDRV_STATUS_TDRE)) {
            if (timeout == 0U) {
                self->diag.last_error = HAL_ERR_TIMEOUT;
                if (written != NULL) {
                    *written = done;
                }
                return HAL_ERR_TIMEOUT;
            }
            timeout--;
        }
        UartDrv_TxData(&s_drv, (uint16_t)data[i]);
        done++;
    }
    if (written != NULL) {
        *written = done;
    }
    return HAL_OK;
}

/* 接收: 非阻塞从环形缓冲取数据, 无数据时 read_cnt=0 且返回 HAL_OK */
static hal_status_t uart_read(hal_uart_t *self, uint8_t *data,
                              uint32_t len, uint32_t *read_cnt)
{
    uint32_t n;

    if (read_cnt != NULL) {
        *read_cnt = 0U;
    }
    if ((data == NULL) || (len == 0U)) {
        return HAL_ERR_PARAM;
    }
    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }

    n = (uint32_t)lwrb_read(&s_rx_ring, data, (lwrb_sz_t)len);
    if (read_cnt != NULL) {
        *read_cnt = n;
    }
    return HAL_OK;
}

/* 任务上下文: 触发接收回调 (M7/M8), 需在任务/主循环周期调用 */
static void uart_poll(hal_uart_t *self)
{
    hal_uart_rx_callback_t cb;
    static uint8_t s_buf[16];   /* 持久 buffer, 回调期间有效 (M6) */

    HAL_UNUSED(self);

    cb = s_rx_cb;
    if (cb == NULL) {
        return;   /* 无回调, 数据留在 ring 供 read() 使用 */
    }
    if (s_rx_pending != 0U) {
        lwrb_sz_t remaining;

        /* 先清通知，再只消费本轮快照。ISR 追加数据时会重新置位。 */
        s_rx_pending = 0U;
        remaining = lwrb_get_full(&s_rx_ring);
        while (remaining > 0U) {
            lwrb_sz_t count = (remaining > sizeof(s_buf)) ? sizeof(s_buf) : remaining;
            lwrb_sz_t n = lwrb_read(&s_rx_ring, s_buf, count);

            if (n == 0U) {
                s_rx_pending = 1U;
                break;
            }
            remaining -= n;
            cb(s_buf, (uint32_t)n);
        }
    }
}

static void uart_set_rx_callback(hal_uart_t *self, hal_uart_rx_callback_t cb)
{
    HAL_UNUSED(self);

    s_rx_cb = cb;
    if (cb != NULL) {
        /* 若已有缓存数据, 置 pending 让 poll 尽快投递 (M5) */
        if (lwrb_get_full(&s_rx_ring) > 0U) {
            s_rx_pending = 1U;
        }
    }
}

static void uart_get_diag(hal_uart_t *self, hal_uart_diag_t *diag)
{
    if (diag != NULL) {
        /* 临界区保护: 防 ISR 并发更新计数时快照撕裂 */
        hal_irq_critical_enter();
        *diag = self->diag;
        hal_irq_critical_exit();
    }
}

static const hal_uart_ops_t hal_uart2_ops = {
    .init            = uart_init,
    .deinit          = uart_deinit,
    .write           = uart_write,
    .read            = uart_read,
    .poll            = uart_poll,
    .set_rx_callback = uart_set_rx_callback,
    .get_diag        = uart_get_diag,
};

hal_uart_t hal_uart2 = {
    .obj = {
        .name     = "UART2",
        .instance = 2U,
    },
    .ops         = &hal_uart2_ops,
    .initialized = 0U,
    .diag        = {
        .rx_err_count = 0U,
        .rx_ovf_count = 0U,
        .last_error   = HAL_OK,
    },
};
