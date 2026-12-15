# 外设时钟

[返回 HAL](../readme.md)

启动代码管理系统时钟树。HAL 应用外设配置并回读核心、总线和外设频率。驱动用实际时钟计算分频。

## 函数速查

[hal_clock.h](../include/hal_clock.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_clock_init(void)</code> | 初始化时钟模块 |
| <code>hal_status_t hal_clock_cfg_apply(void)</code> | 批量应用配置表（cfg_clock.c） |
| <code>hal_status_t hal_clock_enable(hal_clock_name_t name, uint32_t *freq)</code> | 按配置表登记项使能外设时钟并返回其频率（外设驱动统一入口） |
| <code>hal_status_t hal_clock_disable(hal_clock_name_t name)</code> | 关闭外设时钟（低功耗/故障恢复用） |
| <code>hal_status_t hal_clock_configure(hal_clock_name_t name, hal_clock_source_t src, uint32_t div, bool enable)</code> | 运行时重配某个外设/SCG 分频器时钟（shell 调试用） |
| <code>hal_status_t hal_clock_get_freq(hal_clock_name_t name, uint32_t *freq)</code> | 查询某个时钟当前频率（任意时钟名，含系统时钟树，只读） |
| <code>const hal_clock_err_t *hal_clock_get_last_error(void)</code> | 取最近一次错误记录（量产诊断，shell 打印用） |

## 故障与经验

外设无输出时先读最后错误、源和门控，再看分频。用固定主频代替总线频率会连带影响串口和定时器。

## 建议验证

对照配置表逐路读频率。模拟时钟不可用，确认调用方不使用无效输出。

仅 hal_clock_cvm014x.c 可 include SDK clock_drv.h；系统时钟树由 SystemInit() 管理，本层只读自检，不写系统时钟。
