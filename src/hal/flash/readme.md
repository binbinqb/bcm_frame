# 程序 Flash

[返回 HAL](../readme.md)

按基址和大小先检查目标范围。擦除会扩展到所有相交扇区，调用方必须拥有完整扇区。先擦后写，用控制器命令验证。

## 函数速查

[hal_flash.h](../include/hal_flash.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_flash_init(void)</code> | 初始化 PFlash 模块（幂等） |
| <code>uint32_t hal_flash_base(void)</code> | 查询 PFlash 基址（只读，来自 SDK 配置回读） |
| <code>uint32_t hal_flash_size(void)</code> | 查询 PFlash 容量（只读，来自 SDK 配置回读） |
| <code>bool hal_flash_is_range_ok(uint32_t addr, uint32_t size)</code> | 判断 [addr, addr+size) 是否完全落在 PFlash 范围内 |
| <code>hal_status_t hal_flash_erase_range(uint32_t addr, uint32_t size)</code> | 擦除 [addr, addr+size) 覆盖的全部 PFlash 扇区 |
| <code>hal_status_t hal_flash_program(uint32_t addr, const uint8_t *data, uint32_t len)</code> | 编程 [addr, addr+len) 到 PFlash（内部按 8 字节 phrase 分解） |
| <code>hal_status_t hal_flash_read(uint32_t addr, uint8_t *buf, uint32_t len)</code> | 读取 PFlash 数据（内存映射直读） |
| <code>hal_status_t hal_flash_is_blank(uint32_t addr, uint32_t len, bool *blank)</code> | 判空：[addr, addr+len) 是否全为 `0xFF` |

## 故障与经验

历史故障中，PFlash 擦除后 CPU 命中了旧缓存行，误报擦除失败。仅关闭区域缓存分配不能让已有行失效，擦后判空和写入校验应使用控制器命令。仅校验请求字节范围可能误擦相邻数据。内存映射直读无法替代 ECC 故障报告。执行位置、中断和同一 Flash 控制器的访问必须协调。

## 建议验证

只在保留测试区验证边界和跨扇区范围。确认越界和非空写入返回错误，禁止用运行镜像做测试。
