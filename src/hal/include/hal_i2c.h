/**
 * @file hal_i2c.h
 * @brief 七位地址主机，每个实例由单一任务串行使用，禁止 ISR 调用。
 * @author  binbina
 * @version V1.0.3
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 修 H01 连带项：订正 `HAL_I2C_MAX_LEN` 的口径（原写“含 mem 地址字节”，与驱动实现和 write/read 语义均矛盾），并在 vtable 里补 mem_write/mem_read 的长度与 HAL_ERR_PARAM 合同 |
 * | V1.0.0 | 2026-10-26 | binbina | 初版：对象 + vtable + inline 包装的 I2C 主设备接口 |
 * | V1.0.2 | 2026-12-15 | binbina | 记录初始化、改速及故障返回值 |
 * @ingroup hal_i2c
 * | V1.0.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_I2C_H
#define HAL_I2C_H

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_i2c I2C 通道抽象层
 * @brief 统一对象 + vtable + inline 包装的 I2C 主设备接口 @ingroup hal_comm @{
 */

/** @brief 默认 I2C 波特率(Hz) */
#define HAL_I2C_DEFAULT_BAUDRATE    ((uint32_t)100000U)
/** @brief 单次传输的数据字节数上限（1~256，不含 mem_write 的寄存器地址字节） */
#define HAL_I2C_MAX_LEN             ((uint32_t)256U)

/** @brief 通道诊断统计信息 */
typedef struct {
    uint32_t      tx_count;      /**< 成功发送次数 */
    uint32_t      rx_count;      /**< 成功接收次数 */
    uint32_t      nack_count;    /**< NACK 次数 */
    uint32_t      timeout_count; /**< 超时次数 */
    uint32_t      error_count;   /**< 其他错误次数 */
    hal_status_t  last_error;    /**< 最近一次错误码 */
} hal_i2c_diag_t;

/** @brief I2C 对象前向声明 */
typedef struct hal_i2c hal_i2c_t;

/**
 * @brief I2C 方法表（vtable，共享 const）
 * @details 所有实例共用一张方法表；新增方法只能追加在末尾，字段顺序冻结。 每个函数指针的首参均为对象自身 @p self。
 */
typedef struct hal_i2c_ops {
    /**
     * @brief 初始化硬件 + 设置波特率
     * @param self 对象 @param baudrate 波特率(Hz)
     * @retval HAL_OK 完成或同速重复初始化，HAL_ERR_ALREADY_INIT 已正常运行且速率不同
     * @retval HAL_ERR_PARAM 速率非 1 至 1000000 Hz 或分频越界，HAL_ERR_HARDWARE 时钟或恢复失败
     */
    hal_status_t (*init)(hal_i2c_t *self, uint32_t baudrate);
    /** @brief 反初始化，释放硬件 */
    hal_status_t (*deinit)(hal_i2c_t *self);
    /** @brief 动态调整波特率，范围同 init。未初始化返回 HAL_ERR_NOT_INIT，故障锁存返回 HAL_ERR_HARDWARE */
    hal_status_t (*set_baudrate)(hal_i2c_t *self, uint32_t baudrate);
    /**
     * @brief 写数据(带 STOP)
     * @retval HAL_OK / @ref HAL_ERR_I2C_NACK / @ref HAL_ERR_TIMEOUT
     */
    hal_status_t (*write)(hal_i2c_t *self, uint16_t slave_addr,
                          const uint8_t *data, uint32_t len);
    /** @brief 读数据(带 STOP) */
    hal_status_t (*read)(hal_i2c_t *self, uint16_t slave_addr,
                         uint8_t *data, uint32_t len);
    /**
     * @brief 写寄存器(1 字节地址)
     * @param len 数据字节数，1~@ref HAL_I2C_MAX_LEN（不含 mem_addr）
     * @retval HAL_ERR_PARAM len 为 0 或超过上限（含 UINT32_MAX 等极端值）
     */
    hal_status_t (*mem_write)(hal_i2c_t *self, uint16_t slave_addr,
                              uint8_t mem_addr, const uint8_t *data, uint32_t len);
    /**
     * @brief 读寄存器(1 字节地址, RESTART)
     * @param len 数据字节数，1~@ref HAL_I2C_MAX_LEN
     * @retval HAL_ERR_PARAM len 为 0 或超过上限
     */
    hal_status_t (*mem_read)(hal_i2c_t *self, uint16_t slave_addr,
                             uint8_t mem_addr, uint8_t *data, uint32_t len);
    /** @brief 查询当前波特率 */
    uint32_t (*get_baudrate)(hal_i2c_t *self);
    /** @brief 读取诊断统计 */
    void (*get_diag)(hal_i2c_t *self, hal_i2c_diag_t *diag);
} hal_i2c_ops_t;

/**
 * @brief I2C 对象
 * @details 首两成员顺序冻结（@ref hal_obj_t + ops 指针），后续字段只追加不改序。
 * @warning 私有字段(initialized/baudrate/diag)禁止外部直接读写， 统一通过 inline 包装或 get_diag 访问。
 */
struct hal_i2c {
    hal_obj_t            obj;          /**< 基类(name + instance)，首成员冻结 */
    const hal_i2c_ops_t *ops;          /**< 方法表 vtable，次成员冻结 */

    uint8_t              initialized;  /**< 硬件已初始化标志 */
    uint32_t             baudrate;     /**< 当前波特率(Hz) */
    hal_i2c_diag_t       diag;         /**< 通道诊断统计 */
    uint8_t              faulted;      /**< **总线恢复失败**标志（追加字段，不改序）*/
};

/**
 * @note 诊断统计里的 `last_error` 会保留最后一次真实错误码，便于事后定位。
 * @warning 产品代码不要用"反复 init"绕过 faulted —— 那是把硬件问题变成 软件重启循环。SCL 被拉死应走总线清除（发送 9 个时钟）或断电。
 */

/** @brief I2C0 实例：PTA2=SDA, PTA3=SCL(ALT3, 开漏) */
extern hal_i2c_t hal_i2c0;

/**
 * @brief 按 cfg_i2c 表初始化所有 I2C 通道（框架层入口，实现在 hal_i2c.c） 遍历 cfg_i2c_channels[]，依次 hal_i2c_init(bus, default_baudrate)。 应用层只调本函数，不直接引用 cfg 表 —— 新增通道只需在表加一行。
 * @retval HAL_OK 全部成功；@ref HAL_ERR_HARDWARE 至少一个通道失败
 * @pre hal_port_init() 已完成（I2C 引脚已配开漏 + ALT 复用）
 */
hal_status_t hal_i2c_start(void);

/** @brief 初始化硬件 + 设置波特率 */
static inline hal_status_t hal_i2c_init(hal_i2c_t *self, uint32_t baudrate)
{
    return self->ops->init(self, baudrate);
}

/** @brief 反初始化 */
static inline hal_status_t hal_i2c_deinit(hal_i2c_t *self)
{
    return self->ops->deinit(self);
}

/** @brief 动态调整波特率，范围同 init。未初始化返回 HAL_ERR_NOT_INIT，故障锁存返回 HAL_ERR_HARDWARE */
static inline hal_status_t hal_i2c_set_baudrate(hal_i2c_t *self, uint32_t baudrate)
{
    return self->ops->set_baudrate(self, baudrate);
}

/** @brief 写数据(带 STOP) */
static inline hal_status_t hal_i2c_write(hal_i2c_t *self, uint16_t slave_addr,
                                         const uint8_t *data, uint32_t len)
{
    return self->ops->write(self, slave_addr, data, len);
}

/** @brief 读数据(带 STOP) */
static inline hal_status_t hal_i2c_read(hal_i2c_t *self, uint16_t slave_addr,
                                        uint8_t *data, uint32_t len)
{
    return self->ops->read(self, slave_addr, data, len);
}

/** @brief 写寄存器(1 字节地址) */
static inline hal_status_t hal_i2c_mem_write(hal_i2c_t *self, uint16_t slave_addr,
                                             uint8_t mem_addr,
                                             const uint8_t *data, uint32_t len)
{
    return self->ops->mem_write(self, slave_addr, mem_addr, data, len);
}

/** @brief 读寄存器(1 字节地址, RESTART) */
static inline hal_status_t hal_i2c_mem_read(hal_i2c_t *self, uint16_t slave_addr,
                                            uint8_t mem_addr,
                                            uint8_t *data, uint32_t len)
{
    return self->ops->mem_read(self, slave_addr, mem_addr, data, len);
}

/** @brief 查询当前波特率 */
static inline uint32_t hal_i2c_get_baudrate(hal_i2c_t *self)
{
    return self->ops->get_baudrate(self);
}

/** @brief 读取诊断统计 */
static inline void hal_i2c_get_diag(hal_i2c_t *self, hal_i2c_diag_t *diag)
{
    self->ops->get_diag(self, diag);
}

/**
 * @}
 */ /* end of defgroup hal_i2c */

#ifdef __cplusplus
}
#endif

#endif /* HAL_I2C_H */
