# I2C 主机

[返回 HAL](../readme.md)

每条总线由单任务串行操作。传七位地址 0 至 0x7F，不附加读写位。长度 1 至 256 字节，mem 接口额外发送一个寄存器地址字节。mem_read 使用重复起始。

## 函数速查

[hal_i2c.h](../include/hal_i2c.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_i2c_start(void)</code> | 按 cfg_i2c 表初始化所有 I2C 通道（框架层入口，实现在 hal_i2c.c） |
| <code>hal_status_t hal_i2c_init(hal_i2c_t *self, uint32_t baudrate)</code> | 初始化硬件 + 设置波特率 |
| <code>hal_status_t hal_i2c_deinit(hal_i2c_t *self)</code> | 反初始化 |
| <code>hal_status_t hal_i2c_set_baudrate(hal_i2c_t *self, uint32_t baudrate)</code> | 动态调整波特率，范围同 init。未初始化返回 HAL_ERR_NOT_INIT，故障锁存返回 HAL_ERR_HARDWARE |
| <code>hal_status_t hal_i2c_write(hal_i2c_t *self, uint16_t slave_addr, const uint8_t *data, uint32_t len)</code> | 写数据(带 STOP) |
| <code>hal_status_t hal_i2c_read(hal_i2c_t *self, uint16_t slave_addr, uint8_t *data, uint32_t len)</code> | 读数据(带 STOP) |
| <code>hal_status_t hal_i2c_mem_write(hal_i2c_t *self, uint16_t slave_addr, uint8_t mem_addr, const uint8_t *data, uint32_t len)</code> | 写寄存器(1 字节地址) |
| <code>hal_status_t hal_i2c_mem_read(hal_i2c_t *self, uint16_t slave_addr, uint8_t mem_addr, uint8_t *data, uint32_t len)</code> | 读寄存器(1 字节地址, RESTART) |
| <code>uint32_t hal_i2c_get_baudrate(hal_i2c_t *self)</code> | 查询当前波特率 |
| <code>void hal_i2c_get_diag(hal_i2c_t *self, hal_i2c_diag_t *diag)</code> | 读取诊断统计 |

## 故障与经验

原实现重复 init 会先清 faulted，未重配就返回。现在先验证恢复结果再配置。正常同速 init 幂等，异速返回 HAL_ERR_ALREADY_INIT，改速使用 set_baudrate。SCL 为 1 至 1000000 Hz 且总线时钟除以 SCL 必须在 2 至 65535 内。

## 收尾顺序

读操作逐条发命令并取回数据，避免超过 16 深度 FIFO。最后一字节后仍要等 STOP。错误时请求 ABORT、检查自清、排空 RX 并清标志。轮询次数是有限预算，不能换算成固定毫秒数。保留原始错误供诊断。

## 建议验证

验证 0、256、257、UINT32_MAX 长度，地址 0x80，零速率及 NACK。恢复失败后读写与改速均应拒绝，排除总线故障再初始化。检查 STOP 后再访问下一设备。
