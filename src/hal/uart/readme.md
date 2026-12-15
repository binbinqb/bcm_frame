# 串口

[返回 HAL](../readme.md)

中断接收，任务发送。read 与回调加 poll 二选一。回调数据仅在调用期间有效，禁止重入或切换消费者。发送超时检查 written，避免重发已写部分。

## 函数速查

[hal_uart.h](../include/hal_uart.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_uart_start(void)</code> | 按 cfg_uart_channels[] 表初始化所有 UART 通道 |
| <code>hal_status_t hal_uart_init(hal_uart_t *self, const hal_uart_cfg_t *cfg)</code> | 初始化硬件 |
| <code>hal_status_t hal_uart_deinit(hal_uart_t *self)</code> | 反初始化 |
| <code>hal_status_t hal_uart_write(hal_uart_t *self, const uint8_t *data, uint32_t len, uint32_t *written)</code> | 阻塞发送 |
| <code>hal_status_t hal_uart_read(hal_uart_t *self, uint8_t *data, uint32_t len, uint32_t *read_cnt)</code> | 非阻塞接收 |
| <code>void hal_uart_poll(hal_uart_t *self)</code> | 任务串行投递本轮快照，回调禁止重入或切换消费者 |
| <code>void hal_uart_set_rx_callback(hal_uart_t *self, hal_uart_rx_callback_t callback)</code> | 注册接收回调 |
| <code>void hal_uart_get_diag(hal_uart_t *self, hal_uart_diag_t *diag)</code> | 读取诊断统计 |

## 故障与经验

先发布初始化状态并搬运已到字节，再开中断。接收环满丢新并增加 rx_ovf_count。ISR 只写、任务只读，生产者不能跳过旧数据。单次搬运最多 256 字节，poll 仅分发本轮快照，每批最多 16 字节。

## 建议验证

连续输入超过环容量，核对旧数据顺序、溢出计数和回调期间追加的数据。新到字节应留给下一轮。发送端每字节独立轮询，长报文会累积阻塞时间。
