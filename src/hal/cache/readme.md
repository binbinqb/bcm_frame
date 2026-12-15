# Flash 缓存

[返回 HAL](../readme.md)

初始化后按区域配置可缓存性。R0 对应 PFlash，R2 对应 DFlash。修改前记录使能状态和原始控制字，测量结束恢复。

## 函数速查

[hal_cache.h](../include/hal_cache.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_cache_init(void)</code> | 初始化 cache 模块（幂等） |
| <code>hal_status_t hal_cache_enable(void)</code> | 使能 cache（按推荐策略写 CTRL） |
| <code>hal_status_t hal_cache_disable(void)</code> | 旁路 cache（`CTRL = 0`，等价于 B3.6 之前的现状） |
| <code>bool hal_cache_is_enabled(void)</code> | 查询 cache 当前是否使能 |
| <code>hal_status_t hal_cache_region_set(bool r0_cacheable, bool r2_cacheable)</code> | 设置两个 region 的可缓存性位 |
| <code>hal_status_t hal_cache_flush(hal_cache_flush_mode_t mode)</code> | 使 cache 中所有行失效 |
| <code>uint32_t hal_cache_ctrl_raw(void)</code> | 读回 `CACHE->CTRL` 原始值（诊断用） |
| <code>uint32_t hal_cache_hit_count(void)</code> | 读命中计数器 |
| <code>uint32_t hal_cache_miss_count(void)</code> | 读未命中计数器 |
| <code>void hal_cache_counter_reset(void)</code> | 清零命中/未命中计数器 |
| <code>hal_status_t hal_cache_probe(uint32_t addr, uint32_t repeat, uint32_t *cycles, uint32_t *hit, uint32_t *miss)</code> | 探测某地址的可缓存性（耗时法，零插桩测量原语） |

## 故障与经验

调试器读数与 CPU 读取路径可能不同。历史测量中可缓存读取约 9 周期，禁用后 PFlash 约 80、DFlash 约 24 周期，不能作为其他时钟配置的保证。

## 建议验证

用同一四字节对齐地址、相同非零重复次数对照命中和未命中计数。禁止探测带读副作用的寄存器。

flush 提供 EN 翻转与 FLS_EN 脉冲两种方式；旁路状态（CTRL.EN=0）下 region 设置与 flush 返回 HAL_ERR_NOT_READY。命中/未命中计数器为只读语义，清零按裸地址写。
