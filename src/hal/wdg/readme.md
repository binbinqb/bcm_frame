# 看门狗

[返回 HAL](../readme.md)

完成装配和时基初始化后启动。周期任务按配置维护各路看门狗，检查启用状态、配置回读和诊断。

## 函数速查

[hal_wdg.h](../include/hal_wdg.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_wdg_init(void)</code> | 初始化所有已配置的看门狗 |
| <code>hal_status_t hal_wdg_enable(void)</code> | 启动所有已配置的看门狗 |
| <code>hal_status_t hal_wdg_start(void)</code> | 一步启动看门狗(init + enable) |
| <code>void hal_wdg_task(void)</code> | 喂狗任务(放主循环) |
| <code>hal_status_t hal_wdg_feed(uint8_t idx)</code> | 手动喂某一路 |
| <code>hal_status_t hal_wdg_arm(uint8_t idx)</code> | 运行时启用指定看门狗 |
| <code>hal_status_t hal_wdg_hold(uint8_t idx, bool hold)</code> | 台架诊断：暂停 / 恢复 |
| <code>hal_status_t hal_wdg_get_diag(uint8_t idx, hal_wdg_diag_t *out)</code> | 查询某一路运行时诊断 |
| <code>uint8_t hal_wdg_count(void)</code> | 获取配置的路数 |
| <code>const hal_wdg_cfg_t *hal_wdg_get_cfg(uint8_t idx)</code> | 获取某一路的配置指针 |
| <code>uint32_t hal_wdg_get_toval(uint8_t idx)</code> | 回读某一路内部 WDG 的实际 TOVAL(诊断用) |
| <code>bool hal_wdg_is_cfg_ok(uint8_t idx)</code> | 查询某一路内部 WDG 的配置是否真的写进去了(回读校验结果) |

## 故障与经验

配置成功与实际启动是两个状态。启动过早会缩短首次服务窗口，长阻塞操作也可能推迟服务。诊断暂停会影响复位行为，仅限隔离台架。

## 建议验证

核对各路配置、运行状态和服务周期。复位原因通过启动快照追溯，未编译通道不能依据全零状态判断正常。

内部看门狗时钟 LPO128K 经 256 分频，1 tick = 2 ms；超时值 16 位，超范围时钳到上限。SPI 类型尚未实现，init 返回 HAL_ERR_NOT_SUPPORTED，且该路不可喂狗。
