# SPI 主机

[返回 HAL](../readme.md)

单任务串行传输，禁止在 ISR 中调用。配置模式 0 至 3、片选 0 至 3，帧宽 8、16 或 32 位。len 是 1 至 256 帧，缓冲元素类型和对齐必须对应帧宽。重复 init 返回 HAL_ERR_ALREADY_INIT，先 deinit 再切换配置。

## 函数速查

[hal_spi.h](../include/hal_spi.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_spi_start(void)</code> | 按 cfg_spi_channels[] 表初始化所有 SPI 通道 |
| <code>hal_status_t hal_spi_init(hal_spi_t *self, const hal_spi_cfg_t *cfg)</code> | 按配置初始化通道 |
| <code>hal_status_t hal_spi_deinit(hal_spi_t *self)</code> | 去初始化通道 |
| <code>hal_status_t hal_spi_transfer(hal_spi_t *self, const void *tx, void *rx, uint32_t len)</code> | 全双工收发(阻塞) |
| <code>hal_status_t hal_spi_write(hal_spi_t *self, const void *tx, uint32_t len)</code> | 只发(接收丢弃) |
| <code>hal_status_t hal_spi_read(hal_spi_t *self, void *rx, uint32_t len)</code> | 只收(发哑数据产生时钟) |
| <code>uint32_t hal_spi_get_baudrate(hal_spi_t *self)</code> | 查询当前波特率 |
| <code>void hal_spi_get_diag(hal_spi_t *self, hal_spi_diag_t *diag)</code> | 读取诊断统计 |

## 故障与经验

原先只看毫秒差值，时基停滞会卡在 FIFO 等待。现在整次传输共用 100 ms 和 16000000 次轮询上限，任一耗尽返回 HAL_ERR_TIMEOUT。超时会请求释放片选，不能据此认定 FIFO 已清空。

## 调试命令

先用 `spi list` 核对配置表下标。读写命令仅接受已初始化的 8 位通道。用 `spi r 0 4` 读四字节，`spi x 0 01 80 00` 全双工交换三字节，`spi info 0` 查询统计。字节缓冲最多 32 字节，不能直接用于宽帧。

## 建议验证

回环验证三种帧宽。阻塞 TX、RX 并冻结 tick，检查超时计数和片选。超时后先确认控制器空闲并重新初始化，再发下一笔。
