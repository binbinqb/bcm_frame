# 公共类型与诊断

[返回 HAL](../readme.md)

hal_types.h 定义共享配置，hal_fwd.h 用于只依赖指针的声明，hal_comm.h 提供状态码、断言和错误记录，hal_log.h 提供日志接口。

## 函数速查

[hal_comm.h](hal_comm.h)、[hal_log.h](hal_log.h)、[hal_types.h](hal_types.h)、[hal_fwd.h](hal_fwd.h) 中列出参数范围、返回值和调用条件。

| 函数签名 | 用途 |
|---|---|
| <code>void hal_assert_fail(const char *file, uint32_t line)</code> | 记录断言失败位置并通知钩子 |
| <code>uint32_t hal_assert_count(void)</code> | 取断言累计次数（只增不清；0 = 从未发生） |
| <code>hal_status_t hal_assert_get_last(hal_assert_info_t *out)</code> | 取最近一次断言失败的现场 |
| <code>void hal_assert_hook(const char *file, uint32_t line)</code> | 断言通知钩子（弱符号，默认空实现） |
| <code>hal_status_t hal_get_version(hal_version_t *out)</code> | 取 HAL 库版本信息 |
| <code>void hal_error_dispatch(hal_status_t status, hal_err_t err)</code> | 致命错误分发（P2 落点）—— HAL 内部统一入口 |
| <code>void hal_user_error_hook(hal_status_t status, hal_err_t err)</code> | 应用层致命错误处理钩子（弱符号，默认空实现） |
| <code>uint32_t hal_error_count(void)</code> | 取致命错误累计次数（P2 级，只增不清；0 = 从未发生） |
| <code>hal_status_t hal_error_get_last(hal_err_t *out)</code> | 取最近一次致命错误的上下文 |
| <code>void hal_log_emit(hal_log_level_t lv, const char *fmt, ...)</code> | 日志输出后端入口（弱符号，默认空实现） |

## 故障与经验

错误钩子可能来自 ISR，不能阻塞。计数与最近记录只反映快照，不能作为完整事件队列。公开对象的状态字段由驱动维护。

## 建议验证

单独包含各公开头文件，检查无厂商依赖。触发一次受控参数错误，核对计数和最后一次错误信息。
