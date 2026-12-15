# 时钟监测

[返回 HAL](../readme.md)

配置监测通道后启动，读取高限、低限与总故障。中断回调只记录事件，耗时诊断交给任务。

## 函数速查

[hal_cmu.h](../include/hal_cmu.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_cmu_init(void)</code> | 初始化并启动 CMU 监测（按 cfg_cmu 表配置各通道） |
| <code>hal_status_t hal_cmu_start(hal_cmu_ch_t ch)</code> | 单独启动某通道监测（若 init 时该通道未使能，可后续补启） |
| <code>hal_status_t hal_cmu_stop(hal_cmu_ch_t ch)</code> | 停止某通道监测 |
| <code>hal_status_t hal_cmu_is_fault(hal_cmu_ch_t ch, bool *high, bool *low, bool *fault)</code> | 读取某通道是否发生超限故障 |
| <code>hal_status_t hal_cmu_clear(hal_cmu_ch_t ch)</code> | 清除某通道故障标志并恢复监测（故障处理完毕后调用） |

## 故障与经验

先保存故障方向和通道再清标志。优先级 0 的监测中断能穿透 BASEPRI，普通任务临界区不能保护它写入的共享状态。

## 建议验证

分别检查高低限事件、清除后回读和停用后的行为。
