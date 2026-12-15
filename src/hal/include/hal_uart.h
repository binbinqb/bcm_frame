/**
 * @file hal_uart.h
 * @brief UART 接收环满丢新。read 和 poll 只能选择一个消费者，发送与配置由任务串行调用。
 * @author  binbina
 * @version V1.0.3
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次实例 extern 声明按 CONFIG_UART_n 裁剪，避免关闭的实例仍被引用 |
 * | V1.0.2 | 2026-12-15 | binbina | 修正队列溢出策略与回调执行范围 |
 * @ingroup hal_uart
 * | V1.0.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_UART_H
#define HAL_UART_H

#include "hal_comm.h"
#include "hal_types.h"   /* hal_uart_*_t / hal_uart_cfg_t 数据契约(B3 下沉) */
#include "autoconf.h"    /* CONFIG_UART_n — 实例声明随配置裁剪（WB-03） */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_uart UART 通道抽象层
 * @brief 统一对象 + vtable + inline 包装的 UART 通道接口 @ingroup hal_comm @{
 */

/** @brief 默认配置: 115200-8N1, 中断接收, 无流控, 普通 UART */
#define HAL_UART_CFG_DEF { \
    .baud = HAL_UART_BAUD_115200, .rx_mode = HAL_UART_RX_MODE_INTERRUPT, \
    .flow = HAL_UART_FLOW_NONE, .lin = 0U }

/**
 * @brief 接收回调
 * @param data 接收数据(指向适配层静态缓冲, 回调内立即消费, 不可存引用)
 * @param len 数据长度(字节)
 * @details 在主循环 poll() 上下文调用；与 read() 轮询方式二选一。
 */
typedef void (*hal_uart_rx_callback_t)(const uint8_t *data, uint32_t len);

/** @brief 通道诊断统计信息 */
typedef struct {
    uint32_t     rx_err_count;  /**< 硬件接收错误计数(帧/奇偶/断) */
    uint32_t     rx_ovf_count;  /**< 环形缓冲溢出计数(丢弃新字节数) */
    hal_status_t last_error;    /**< 最近一次错误码 */
} hal_uart_diag_t;

/** @brief UART 对象前向声明 */
typedef struct hal_uart hal_uart_t;

/**
 * @brief UART 方法表（vtable，共享 const）
 * @details 所有实例共用一张方法表；新增方法只能追加在末尾，字段顺序冻结。 每个函数指针的首参均为对象自身 @p self。
 */
typedef struct hal_uart_ops {
    /**
     * @brief 初始化硬件 + 配置波特率/模式
     * @param self 对象 @param cfg 通道配置, 不得为 NULL
     * @retval HAL_OK 成功；@ref HAL_ERR_PARAM / @ref HAL_ERR_ALREADY_INIT / @ref HAL_ERR_HARDWARE(时钟异常)
     */
    hal_status_t (*init)(hal_uart_t *self, const hal_uart_cfg_t *cfg);
    /**
     * @brief 反初始化, 关闭中断并清环形缓冲
     * @retval HAL_OK 成功
     */
    hal_status_t (*deinit)(hal_uart_t *self);
    /**
     * @brief 阻塞发送
     * @param data 待发送数据, 不得为 NULL @param len 长度(字节)
     * @param written [out] 实际写入字节数, 可 NULL(不关心时)
     * @retval HAL_OK 成功；@ref HAL_ERR_PARAM / @ref HAL_ERR_NOT_INIT / @ref HAL_ERR_TIMEOUT(超时, written 记已写字节数)
     */
    hal_status_t (*write)(hal_uart_t *self, const uint8_t *data,
                          uint32_t len, uint32_t *written);
    /**
     * @brief 非阻塞接收(从环形缓冲取)
     * @param data 接收缓冲, 不得为 NULL @param len 期望长度(字节)
     * @param read_cnt [out] 实际读出字节数, 可 NULL(不关心时)
     * @retval HAL_OK 成功(无数据时 read_cnt=0, 非错误)；@ref HAL_ERR_PARAM / @ref HAL_ERR_NOT_INIT
     */
    hal_status_t (*read)(hal_uart_t *self, uint8_t *data,
                         uint32_t len, uint32_t *read_cnt);
    /** @brief 主循环调用: 批量投递接收回调(无回调时 no-op) */
    void (*poll)(hal_uart_t *self);
    /** @brief 注册接收回调(传 NULL 注销) */
    void (*set_rx_callback)(hal_uart_t *self, hal_uart_rx_callback_t callback);
    /** @brief 读取诊断统计 */
    void (*get_diag)(hal_uart_t *self, hal_uart_diag_t *diag);
} hal_uart_ops_t;

/**
 * @brief UART 对象
 * @details 首两成员顺序冻结（@ref hal_obj_t + ops 指针），后续字段只追加不改序。
 * @warning 私有字段(initialized/diag)禁止外部直接读写, 统一通过 inline 包装或 hal_uart_get_diag 访问。
 */
struct hal_uart {
    hal_obj_t            obj;          /**< 基类(name + instance)，首成员冻结 */
    const hal_uart_ops_t *ops;         /**< 方法表 vtable，次成员冻结 */

    uint8_t              initialized;  /**< 硬件已初始化标志 */
    hal_uart_diag_t      diag;         /**< 通道诊断统计 */
};

#if defined(CONFIG_UART_0)
/** @brief UART0 实例 */
extern hal_uart_t hal_uart0;
#endif
#if defined(CONFIG_UART_1)
/** @brief UART1 实例 */
extern hal_uart_t hal_uart1;
#endif
#if defined(CONFIG_UART_2)
/** @brief UART2 实例(shell 命令入口) */
extern hal_uart_t hal_uart2;
#endif
#if defined(CONFIG_UART_3)
/** @brief UART3 实例 */
extern hal_uart_t hal_uart3;
#endif

/**
 * @brief 按 cfg_uart_channels[] 表初始化所有 UART 通道
 * @return @ref hal_status_t
 * @retval HAL_OK 全部通道初始化成功
 * @retval HAL_ERR_HARDWARE 至少一个通道初始化失败(单通道失败不中断, 继续其余)
 * @pre hal_port_init() 已执行(UART 引脚已配 ALT 复用)
 * @note UART2 是 hal_sh Shell 入口, 须先本函数再 hal_sh_port_init()。
 */
hal_status_t hal_uart_start(void);

/** @brief 初始化硬件 */
static inline hal_status_t hal_uart_init(hal_uart_t *self,
                                         const hal_uart_cfg_t *cfg)
{
    return self->ops->init(self, cfg);
}

/** @brief 反初始化 */
static inline hal_status_t hal_uart_deinit(hal_uart_t *self)
{
    return self->ops->deinit(self);
}

/** @brief 阻塞发送 */
static inline hal_status_t hal_uart_write(hal_uart_t *self, const uint8_t *data,
                                          uint32_t len, uint32_t *written)
{
    return self->ops->write(self, data, len, written);
}

/** @brief 非阻塞接收 */
static inline hal_status_t hal_uart_read(hal_uart_t *self, uint8_t *data,
                                         uint32_t len, uint32_t *read_cnt)
{
    return self->ops->read(self, data, len, read_cnt);
}

/** @brief 任务串行投递本轮快照，回调禁止重入或切换消费者 */
static inline void hal_uart_poll(hal_uart_t *self)
{
    self->ops->poll(self);
}

/** @brief 注册接收回调 */
static inline void hal_uart_set_rx_callback(hal_uart_t *self,
                                            hal_uart_rx_callback_t callback)
{
    self->ops->set_rx_callback(self, callback);
}

/** @brief 读取诊断统计 */
static inline void hal_uart_get_diag(hal_uart_t *self, hal_uart_diag_t *diag)
{
    self->ops->get_diag(self, diag);
}

/**
 * @}
 */ /* end of defgroup hal_uart */

#ifdef __cplusplus
}
#endif

#endif /* HAL_UART_H */
