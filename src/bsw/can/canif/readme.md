# CanIf

主循环先调用 CanIf_Init，再注册 CanIf_RegisterRxLink 和 CanIf_RegisterTxConfirm。通过 CanIf_SetControllerMode 启动目标通道。周期执行 hal_can_poll_all 后调用 CanIf_MainFunction。不得另行占用 HAL 的全局发送确认回调。

| 操作 | 约定 |
|---|---|
| CanIf_Init | 幂等。校验通道、逻辑邮箱、重复 HRH、PDU 区间、ID、掩码、DLC 和缓冲深度。默认 PDU 权限 ONLINE |
| CanIf_SetControllerMode / GetControllerMode | 按通道启停和查询实际启动态。停止时清理本通道软件队列，保留 PDU 权限 |
| CanIf_SetPduMode / GetPduMode | OFFLINE、RX_ONLY、TX_ONLY、ONLINE 独立控制收发。禁发会取消队列中请求，在途帧按实际结果确认。权限在分发时检查 |
| CanIf_Transmit | 按 TxPduId 查表，长度须与配置一致。成功表示已受理，结果由确认回调返回。忙且队满返回 HAL_ERR_CAN_TX_FULL |
| CanIf_RxIndication | HAL 轮询回调，按控制器和逻辑邮箱定位 HRH。软件过滤比较 IDE 和掩码，再检查 DLC。数据仅回调期间有效 |
| CanIf_TxConfirmation | 按令牌查找在途请求，核对控制器和 ID。取消、错误与成功分别统计 |
| CanIf_GetStats / GetTxCount / GetTxInfo / GetTxState | 查看累计值、发送配置和排队状态。tx_buffered 包含同 PDU 在途时入队的请求 |

模式切换与主函数在同一主循环串行调用。切换期间同路重入切换返回 BUSY，提交返回 NOT_READY。控制器停止和 PDU 离线分开管理。Bus-Off 时拒绝新请求，恢复策略归上层。当前板级常规配置保留 CAN0 的诊断入口，开发板回显使用独立表。

## 回归

在仓库根目录运行 python scripts/tests/run_canif_mingw.py。复用原有测试桩、真实 CanIf 与 lwrb，覆盖排队、超时、迟到确认、停启世代、Bus-Off 准入和通道权限。负对照分别破坏令牌匹配、发送权限和队列取消。全收 HRH 也必须拒绝越界 ID，原测试使用的 0x999 超过标准帧上限。

[双路台架记录](../../../../project/hal_evk/readme.md) 包含接线、回显协议、诊断入口隔离和单路停启。该测试只验证 CanIf 边界。
