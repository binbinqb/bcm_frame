# 短临界区

[返回 HAL](../readme.md)

enter 返回原 PRIMASK，exit 按后进先出顺序原样传回。0 和 1 都是有效令牌。只保护几个共享字段的复制或更新。

## 函数速查

[hal_osif.h](../include/hal_osif.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_osif_crit_t hal_osif_critical_enter(void)</code> | 进入临界区（屏蔽全部可屏蔽中断） |
| <code>void hal_osif_critical_exit(hal_osif_crit_t token)</code> | 退出临界区，恢复到进入前的屏蔽状态 |

## 故障与经验

CMU 等高优先级中断可以穿透 BASEPRI。PRIMASK 覆盖可屏蔽中断，仍无法阻挡 NMI 和 HardFault。临界区内禁止等待、打印、回调及驱动操作。

## 建议验证

分别从开中断和已屏蔽状态连续进入两次，逐层退出，核对每一步原状态。
