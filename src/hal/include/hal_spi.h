/**
 * @file hal_spi.h
 * @brief SPI 主机。单任务串行调用，禁止 ISR 访问。len 为 1 至 256 帧，缓冲元素宽度须与帧宽相同。
 * @author  binbina
 * @version V2.0.1
 * @ingroup hal_spi
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V2.0.0 | 2026-12-15 | binbina | 说明重复初始化、帧单位、并发与超时约束 |
 * | V2.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_SPI_H
#define HAL_SPI_H

#include "hal_comm.h"
#include "hal_types.h"   /* hal_spi_*_t / hal_spi_cfg_t 数据契约(B3 下沉) */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_spi SPI 总线抽象层
 * @brief 平台无关的 SPI 通道接口与数据结构 @ingroup hal_comm @{
 */

/** @brief 事务超时（ms）。时基停滞时由有限轮询兜底，均返回 HAL_ERR_TIMEOUT。 */
#define HAL_SPI_TIMEOUT_MS     ((uint32_t)100U)

/** @brief 单次传输最大帧数 非硬件 FIFO 限制(传输内部已分批), 而是防止调用者传入异常长度。 */
#define HAL_SPI_MAX_LEN        ((uint32_t)256U)

/** @brief 只读时发送的哑数据 全双工硬件必须发数据才能产生时钟, 故读操作需填充此值。 */
#define HAL_SPI_DUMMY_DATA     ((uint32_t)0xFFU)

/** @brief 通道诊断统计信息 */
typedef struct {
    uint32_t     tx_count;       /**< 成功发送次数   */
    uint32_t     rx_count;       /**< 成功接收次数   */
    uint32_t     timeout_count;  /**< 超时次数       */
    uint32_t     error_count;    /**< 其他错误次数   */
    hal_status_t last_error;     /**< 最近一次错误码 */
} hal_spi_diag_t;

/** @brief SPI 对象前向声明 */
typedef struct hal_spi hal_spi_t;

/**
 * @brief SPI 方法表（vtable，共享 const）
 * @details 所有实例共用一张方法表；新增方法只能追加在末尾，字段顺序冻结。 每个函数指针的首参均为对象自身 @p self。
 */
typedef struct hal_spi_ops {
    /**
     * @brief 按配置初始化通道
     * @param self 对象 @param cfg 通道配置, 不得为 NULL
     * @retval HAL_OK 成功，重复初始化返回 HAL_ERR_ALREADY_INIT，改配置前先 deinit。
     * @retval HAL_ERR_PARAM 配置非法，HAL_ERR_HARDWARE 时钟失败。
     */
    hal_status_t (*init)(hal_spi_t *self, const hal_spi_cfg_t *cfg);
    /** @brief 去初始化通道(关闭模块, 释放 CS) */
    hal_status_t (*deinit)(hal_spi_t *self);
    /**
     * @brief 全双工收发(阻塞)
     * @param tx 发送缓冲 @param rx 接收缓冲 @param len 帧数
     */
    hal_status_t (*transfer)(hal_spi_t *self, const void *tx, void *rx, uint32_t len);
    /** @brief 只发(接收数据丢弃) */
    hal_status_t (*write)(hal_spi_t *self, const void *tx, uint32_t len);
    /** @brief 只收(内部发 @ref HAL_SPI_DUMMY_DATA 产生时钟) */
    hal_status_t (*read)(hal_spi_t *self, void *rx, uint32_t len);
    /** @brief 查询当前波特率(Hz) */
    uint32_t (*get_baudrate)(hal_spi_t *self);
    /** @brief 读取诊断统计 */
    void (*get_diag)(hal_spi_t *self, hal_spi_diag_t *diag);
} hal_spi_ops_t;

/**
 * @brief SPI 对象
 * @details 首两成员顺序冻结（@ref hal_obj_t + ops 指针），后续字段只追加不改序。
 * @warning 私有字段禁止外部直接读写, 统一通过 inline 包装或 get_diag 访问。
 */
struct hal_spi {
    hal_obj_t            obj;         /**< 基类(name + instance)，首成员冻结 */
    const hal_spi_ops_t *ops;         /**< 方法表 vtable，次成员冻结 */

    uint8_t              initialized; /**< 硬件已初始化标志 */
    uint32_t             baudrate;    /**< 当前波特率(Hz) */
    uint8_t              frame_bits;  /**< 当前帧宽(8/16/32) */
    hal_spi_diag_t       diag;        /**< 通道诊断统计 */
};

/** @brief SPI0 通道实例(实现见 hal_spi0_cvm014x.c) */
extern hal_spi_t hal_spi0;
/** @brief SPI1 通道实例(实现见 hal_spi1_cvm014x.c) */
extern hal_spi_t hal_spi1;
/** @brief SPI2 通道实例(实现见 hal_spi2_cvm014x.c) */
extern hal_spi_t hal_spi2;

/**
 * @brief 按 cfg_spi_channels[] 表初始化所有 SPI 通道
 * @return @ref hal_status_t
 * @retval HAL_OK 全部通道初始化成功
 * @retval HAL_ERR_HARDWARE 至少一个通道初始化失败(单通道失败不中断, 继续其余)
 * @pre hal_port_init() 已执行(SPI 引脚已配 ALT 复用)
 */
hal_status_t hal_spi_start(void);

/** @brief 按配置初始化通道 */
static inline hal_status_t hal_spi_init(hal_spi_t *self, const hal_spi_cfg_t *cfg)
{
    return self->ops->init(self, cfg);
}

/** @brief 去初始化通道 */
static inline hal_status_t hal_spi_deinit(hal_spi_t *self)
{
    return self->ops->deinit(self);
}

/** @brief 全双工收发(阻塞) */
static inline hal_status_t hal_spi_transfer(hal_spi_t *self,
                                            const void *tx, void *rx, uint32_t len)
{
    return self->ops->transfer(self, tx, rx, len);
}

/** @brief 只发(接收丢弃) */
static inline hal_status_t hal_spi_write(hal_spi_t *self, const void *tx, uint32_t len)
{
    return self->ops->write(self, tx, len);
}

/** @brief 只收(发哑数据产生时钟) */
static inline hal_status_t hal_spi_read(hal_spi_t *self, void *rx, uint32_t len)
{
    return self->ops->read(self, rx, len);
}

/** @brief 查询当前波特率 */
static inline uint32_t hal_spi_get_baudrate(hal_spi_t *self)
{
    return self->ops->get_baudrate(self);
}

/** @brief 读取诊断统计 */
static inline void hal_spi_get_diag(hal_spi_t *self, hal_spi_diag_t *diag)
{
    self->ops->get_diag(self, diag);
}

/**
 * @}
 */ /* end of defgroup hal_spi */

#ifdef __cplusplus
}
#endif

#endif /* HAL_SPI_H */
