# CAN 控制器

[返回 HAL](../readme.md)

单实例的 send、poll、stop 和 deinit 由一个任务串行执行。初始化、注册回调、启动后再发送。poll 每轮最多分发 8 帧，按先后顺序交付接收事件，回调内需要长期保存的数据须复制。

## 函数速查

[hal_can.h](../include/hal_can.h)、[hal_can_rx_match.h](../include/hal_can_rx_match.h)、[hal_can_cmd.h](../include/hal_can_cmd.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>hal_status_t hal_can_init(hal_can_t *self)</code> | 初始化硬件 |
| <code>hal_status_t hal_can_deinit(hal_can_t *self)</code> | 反初始化 |
| <code>hal_status_t hal_can_start(hal_can_t *self)</code> | 启动控制器 |
| <code>hal_status_t hal_can_stop(hal_can_t *self)</code> | 停止控制器 |
| <code>hal_status_t hal_can_send(hal_can_t *self, const hal_can_frame_t *frame)</code> | 发送一帧（异步：只投递，不等待发送完成） |
| <code>hal_status_t hal_can_send_tracked(hal_can_t *self, const hal_can_frame_t *frame, uint32_t req_token)</code> | 带令牌发送一帧（异步，确认原样回传该令牌） |
| <code>void hal_can_poll(hal_can_t *self)</code> | 主循环分发接收帧 |
| <code>void hal_can_set_rx_callback(hal_can_t *self, hal_can_rx_callback_t callback)</code> | 注册接收回调 |
| <code>void hal_can_get_diag(hal_can_t *self, hal_can_diag_t *diag)</code> | 读取诊断统计 |
| <code>bool hal_can_is_initialized(hal_can_t *self)</code> | 查询硬件初始化状态 |
| <code>uint32_t hal_can_get_start_gen(hal_can_t *self)</code> | 读取控制器启动世代（每次 start 成功后 +1） |
| <code>bool hal_can_is_started(hal_can_t *self)</code> | 查询控制器启动状态 |
| <code>hal_can_error_state_t hal_can_get_error_state(hal_can_t *self)</code> | 读取控制器错误状态 |
| <code>hal_status_t hal_can_set_listen_only(hal_can_t *self, bool enable)</code> | 设置 listen-only 模式（只收不发） |
| <code>hal_status_t hal_can_set_tx_confirm(hal_can_tx_confirm_t callback)</code> | 注册发送确认回调（全局唯一，覆盖所有控制器实例） |
| <code>hal_status_t hal_can_start_all(void)</code> | 启动所有配置通道 |
| <code>hal_status_t hal_can_stop_all(void)</code> | 停止全部配置通道 |
| <code>hal_status_t hal_can_soft_reset_all(void)</code> | 复位所有已初始化的 CAN 外设（寄存器回复位默认值，同时关中断） |
| <code>hal_status_t hal_can_soft_reset_ch(uint8_t idx)</code> | 软复位指定配置通道 |
| <code>hal_status_t hal_can_start_ch(uint8_t idx)</code> | 启动指定配置通道 |
| <code>hal_status_t hal_can_stop_ch(uint8_t idx)</code> | 停止指定配置通道 |
| <code>hal_status_t hal_can_set_listen_only_ch(uint8_t idx, bool enable)</code> | 设置通道的 listen-only 模式（只收不发）。 |
| <code>void hal_can_poll_all(void)</code> | 轮询所有通道 |
| <code>hal_status_t hal_can_send_ch(uint8_t idx, const hal_can_frame_t *frame)</code> | 经指定配置通道发送 |
| <code>hal_can_t *hal_can_get_ch(uint8_t idx)</code> | 取得通道对象 |
| <code>const char *hal_can_get_ch_name(uint8_t idx)</code> | 读取通道名 |
| <code>uint8_t hal_can_get_ch_count(void)</code> | 读取配置通道数 |
| <code>const hal_can_mb_cfg_t *hal_can_get_ch_mb(uint8_t idx)</code> | 读取通道邮箱配置 |
| <code>uint8_t hal_can_rx_match_mb(const hal_can_mb_filter_t *filter, uint8_t num, uint32_t id, bool is_ext)</code> | 按配置的滤波表为一个已收到的帧求逻辑邮箱号（= 表项索引）。 |
| <code>hal_status_t hal_can_cmd_attach(void)</code> | 注册 CAN 调试 sniffer 回调到所有通道(仅调用一次) |

## 故障与经验

RX 在前，TX 紧随其后。除每实例容量外，总邮箱数还受 MB0 至 MB15 中断覆盖限制。队满丢新并计数，ISR 不能推进消费者读指针。硬件掩码效果需上板核对，不能单凭 RX 统计推断上层已接收。

物理邮箱与逻辑邮箱可能不同。历史台架曾出现帧进入最低空闲邮箱、上层 rx_no_hrh 持续增长的现象。hal_can_rx_match_mb 优先匹配类型和数值，数值兜底仅给出候选。ISR 仍按真实 IDE 拒绝错型帧。排查时同时记录原始 ID、帧类型、匹配表项和上层过滤结果。

过去排查连续帧接收超时时，队列从 32 帧增至 128 帧，故障位置没有改变。最终发现发送端块内停顿超过 100 ms。先查 rx_drop_count 和总线时间戳，再考虑调整队列容量。

## 实例维护

各实例独立保留寄存器、上下文和中断入口，方便逐路调试。修改公共逻辑时同步核对 CAN0、CAN1、CAN2，保留消息 RAM 划分、接收容量和实例标识的区别。RX 过滤数量变化时，TX 邮箱起点随之移动。

## 建议验证

先收标准帧与同数值扩展帧，再检查溢出统计。跟踪发送使用非零且在途唯一的 token，分别验证成功、超时、停机取消各确认一次。拒绝受理的请求不应确认。

## 实现约束

- TX 确认超时 20 ms（500 kbps 满载帧约 0.26 ms）；无 ACK 时降级容量 = TX 邮箱数 / 20 ms，2 个邮箱为 100 帧/s。
- 模式转换（init/start/stop）共用 2 ms DWT 预算，超时返回 HAL_ERR_TIMEOUT，硬件状态未知。
- poll 每次最多分发 8 帧（HAL_CAN_RX_POLL_BUDGET）。
- TX 槽位状态只有 FREE/RESERVED/INFLIGHT 三态，判定空闲只看状态，不用时间戳（毫秒计数可合法为 0）。
- bus-off 锁存后 last_error 恒为 HAL_ERR_CAN_BUS_OFF，直到 start/init 清除；实时总线状态查 hal_can_get_error_state。
- listen-only 直接写 CTRL1.LOM 并回读校验，不做冻结往返（解冻会恢复该位）。
- 接收队列元素为 hal_can_rx_event_t（含控制器、MB、ISR 观测时刻）；SPSC 无锁，ISR 只用 lwrb 写接口、poll 只用读接口，禁止 lwrb_skip（会让读指针出现第二个写者）。
- 修改 cfg 滤波表项数时同步核对本实例容量宏（HAL_CAN_RX_MB_MAX / CAN_RX_MB_LIMIT），超容量在 init 显式拒绝。

## CVM0146 接收排障

在 SDK 解锁邮箱前调用 can_read_rx_cs。偏移量单位是 32 位字，先定位物理邮箱后读控制字。旧实现先读 MB0 再加偏移，导致其他邮箱的 IDE 可能错误。禁止用配置表的 id_type 覆盖硬件读数。

rx_unmatched_count 统计无候选或 IDE 不符，rx_invalid_count 统计远程帧、FD 和超长帧，rx_drop_count 只统计入队失败。总线上被拒绝的帧未必到达 ISR。物理收发邮箱总数还受 MB0 至 MB15 中断覆盖限制，配置生成器会产生编译期断言。详见 [EVK 记录](../../../project/hal_evk/readme.md)。
