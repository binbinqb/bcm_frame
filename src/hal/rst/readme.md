# 复位管理

[返回 HAL](../readme.md)

启动最早阶段锁存原因，再清硬件黏滞位。查询组合原因使用逐位接口。区分整机复位和单外设复位。

## 函数速查

[hal_reset.h](../include/hal_reset.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_reset_init(void)</code> | 初始化复位驱动并锁存本次复位原因快照 |
| <code>hal_reset_cause_t hal_reset_get_cause(void)</code> | 获取本次复位主原因 |
| <code>hal_status_t hal_reset_is_caused(hal_reset_cause_t src, bool *caused)</code> | 查询某复位原因是否参与本次复位 |
| <code>const char *hal_reset_cause_str(hal_reset_cause_t src)</code> | 复位原因 → 可读字符串（诊断/日志/shell 共用） |
| <code>hal_status_t hal_reset_clear_cause(void)</code> | 清除硬件 sticky 位（本次快照保留, 下次复位诊断干净） |
| <code>void hal_reset_system(void)</code> | 整机软复位（NVIC_SystemReset, 触发后不复返） |
| <code>hal_status_t hal_reset_module(hal_reset_module_t mod)</code> | 外设软复位（受限接口: 参数经映射表校验, 越界拒绝） |

## 故障与经验

历史复位标志会跨重启叠加，可能掩盖最近的软件复位。先保留 RAM 快照，再清标志。整机复位调用后不能依赖后续代码执行。

## 建议验证

分别核对上电、软件复位和看门狗复位，清硬件标志后快照仍应可读。
