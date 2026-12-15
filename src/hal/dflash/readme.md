# 数据 Flash

[返回 HAL](../readme.md)

先查容量、基地址和 EEE 模式。CVM014x 按 1 KiB 扇区擦除，按 8 字节 phrase 编程。地址与长度满足对齐后再写。

## 函数速查

[hal_dflash.h](../include/hal_dflash.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_dflash_init(void)</code> | 初始化 DFlash 模块(幂等) |
| <code>hal_status_t hal_dflash_erase(uint32_t addr)</code> | 擦除一个 DFlash 扇区(1KB) |
| <code>hal_status_t hal_dflash_program(uint32_t addr, const uint8_t *data, uint32_t len)</code> | 编程数据到 DFlash(按 8 字节 phrase 分解) |
| <code>hal_status_t hal_dflash_read(uint32_t addr, uint8_t *buf, uint32_t len)</code> | 读取 DFlash 数据(先查 ECC 再搬运) |
| <code>hal_status_t hal_dflash_verify_blank(uint32_t addr, uint32_t len, bool *blank)</code> | 判断区域是否为空(全 0xFF) |
| <code>uint32_t hal_dflash_base(void)</code> | 查询 DFlash 基址(只读) |
| <code>uint32_t hal_dflash_size(void)</code> | 查询 DFlash 总容量(只读) |
| <code>bool hal_dflash_is_eee(void)</code> | 查询 EEE 分区是否有效(只读) |

## 故障与经验

编程前判空，写后回读。读取失败不能解释成空白。与 PFlash 共用资源时由调用方串行访问，避免在中断中擦写。

## 建议验证

仅在隔离测试扇区验证未对齐、末地址、非空重复写和擦后判空。先保存原数据。
