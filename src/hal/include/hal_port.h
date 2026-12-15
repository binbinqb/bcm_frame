/**
 * @version V1.0.1
 * @file hal_port.h
 * @brief MCU 引脚配置、唯一资源注册与当前平台唤醒接口。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_PORT_H
#define HAL_PORT_H

#include "hal_comm.h"
#include "hal_types.h"
#include "hal_fwd.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HAL_PORT_AIN,       /**< 模拟输入 */
    HAL_PORT_DIN,       /**< 数字输入（浮空） */
    HAL_PORT_IPD,       /**< 数字输入 + 下拉（无毛刺） */
    HAL_PORT_QPD,       /**< 数字输入 + 快速下拉 */
    HAL_PORT_QP1,       /**< 数字输入 + 快速下拉 + 上电默认 1 */
    HAL_PORT_IPU,       /**< 数字输入 + 上拉（无毛刺） */
    HAL_PORT_QPU,       /**< 数字输入 + 快速上拉 */
    HAL_PORT_QP0,       /**< 数字输入 + 快速上拉 + 上电默认 0 */
    HAL_PORT_PP0,       /**< 推挽输出，初始 0 */
    HAL_PORT_PP1,       /**< 推挽输出，初始 1 */
    HAL_PORT_OD0,       /**< 开漏输出，初始 0 */
    HAL_PORT_OD1,       /**< 开漏输出，初始 1 */
    HAL_PORT_AFIN,      /**< 复用输入 */
    HAL_PORT_AFPP,      /**< 复用推挽输出 */
    HAL_PORT_AFOD,      /**< 复用开漏输出 */
    HAL_PORT_AOUT,      /**< 模拟输出 */
    HAL_PORT_MODE_COUNT /**< 模式总数（哨兵） */
} HalPort_ModeType;

/** @brief 判断模式是否属于输入或模拟输入，不访问硬件。 */
static inline bool hal_port_mode_is_input(HalPort_ModeType mode)
{
    return (uint32_t)mode < (uint32_t)HAL_PORT_PP0;
}
/** @brief 判断模式是否属于普通数字输出，不访问硬件。 */
static inline bool hal_port_mode_is_output(HalPort_ModeType mode)
{
    return (mode >= HAL_PORT_PP0) && (mode < HAL_PORT_AFIN);
}
/** @brief 判断模式是否属于外设复用，不访问硬件。 */
static inline bool hal_port_mode_is_af(HalPort_ModeType mode)
{
    return (mode >= HAL_PORT_AFIN) && (mode <= HAL_PORT_AFOD);
}

/** @brief 板级物理引脚配置；注册后只读，生命周期覆盖整个运行期。 */
struct HalPort_PinTag {
    const char *bind; /**< 物理位置，例如 PTA2；由平台解析。 */
    HalPort_ModeType mode; /**< 引脚工作模式及输出启动初值。 */
    uint8_t alt;       /**< 复用或模拟输出的 mux 选择，范围 0～7。 */
    uint16_t xcfg;     /**< 平台扩展配置；CVM014x 当前只支持 0。 */
    const char *name; /**< 诊断名称，不作为业务信号 ID。 */
};
typedef const HalPort_PinType *HalPort_HandleType;

#define HAL_PORT_STR_(x) #x
#define HAL_PORT_STR(x) HAL_PORT_STR_(x)
#if defined(__ICCARM__)
#define HAL_PORT_EXPORT(symbol, mode_, bind_, alt_, xcfg_, name_) \
    __root const HalPort_PinType symbol @ "port_pins" = { \
        HAL_PORT_STR(bind_), mode_, alt_, xcfg_, name_ }
#else
#define HAL_PORT_EXPORT(symbol, mode_, bind_, alt_, xcfg_, name_) \
    const HalPort_PinType symbol \
    __attribute__((used, section("port_pins"), aligned(__alignof__(HalPort_PinType)))) = { \
        HAL_PORT_STR(bind_), mode_, alt_, xcfg_, name_ }
#endif
/** @brief 在唯一 port_pins 段注册 port_<name> 常量描述符；不得重复注册物理脚。 */
#define EXPORT_PORT(name, mode, bind, alt) \
    HAL_PORT_EXPORT(port_##name, mode, bind, alt, 0U, #name)
#define EXPORT_PORT_X(name, mode, bind, alt, xcfg) \
    HAL_PORT_EXPORT(port_##name, mode, bind, alt, xcfg, #name)

/**
 * @brief 预检并配置全部注册引脚。
 * @pre 端口时钟与 IRQ 基础设施已就绪；仅启动阶段串行调用，不允许 ISR 调用。
 * @return HAL_OK 表示成功；非法/重复描述符返回 HAL_ERR_PARAM，容量超限返回 HAL_ERR_OVERFLOW，不支持的平台属性返回 HAL_ERR_NOT_SUPPORTED。
 * @note 成功后重复调用不改变引脚电平。预检失败不修改硬件；配置阶段失败不伪造回滚， 保持未就绪，Dio 拒绝访问。必须由启动策略处理失败后才允许重试。
 */
hal_status_t hal_port_init(void);

/** @brief 查询全部引脚是否已成功配置；不触发初始化。 */
bool hal_port_is_initialized(void);

/** @brief 返回只读注册项数量；可在初始化前查询。 */
size_t hal_port_count(void);

/**
 * @brief 按注册表下标查询描述符。
 * @param [in] index 范围为 0 至 count-1；下标顺序不能作为稳定业务 ID。
 * @return 有效 ROM 句柄；越界返回 NULL，句柄在整个运行期有效。
 */
HalPort_HandleType hal_port_at(size_t index);

/**
 * @brief 按诊断名称查找引脚，不改变硬件。
 * @param [in] name 以零结束的名称；允许 NULL，按未找到处理。
 * @return 首个匹配的 ROM 句柄；未找到返回 NULL。业务绑定应直接引用静态对象。
 */
HalPort_HandleType hal_port_find(const char *name);

/**
 * @brief 为已初始化的数字输入注册唤醒事件。
 * @param [in] pin 必须为本注册表中的数字输入句柄。
 * @param [in] edge 有效 HalPort_WakeEdgeType 枚举值。
 * @return HAL_OK；未初始化返回 HAL_ERR_NOT_INIT，参数非法返回 HAL_ERR_PARAM， 不支持的模式/端口返回 HAL_ERR_NOT_SUPPORTED；CVM014x 当前仅支持 PORTA。
 */
hal_status_t hal_port_wake_enable(HalPort_HandleType pin, HalPort_WakeEdgeType edge);

/**
 * @brief 取消一个已初始化数字输入的唤醒配置及历史快照。
 * @param [in] pin 有效数字输入句柄；调用上下文与 enable 相同。
 * @return HAL_OK 或 HAL_ERR_NOT_INIT/HAL_ERR_PARAM/HAL_ERR_NOT_SUPPORTED。
 * @note 最后一个唤醒源取消后禁能 PORTA 中断；不清除其他引脚的命中快照。
 */
hal_status_t hal_port_wake_disable(HalPort_HandleType pin);

/**
 * @brief 读取已初始化数字输入的硬件唤醒配置。
 * @param [in] pin 有效且支持唤醒的数字输入句柄。
 * @param [out] irq_cfg 不得为 NULL；返回平台寄存器原始配置值，仅供诊断。
 * @return HAL_OK 或 HAL_ERR_NOT_INIT/HAL_ERR_PARAM/HAL_ERR_NOT_SUPPORTED；失败不改输出。
 */
hal_status_t hal_port_wake_int_cfg(HalPort_HandleType pin, uint8_t *irq_cfg);

/**
 * @brief 读取硬件唤醒标志，不清标志。
 * @param [in] pin 有效且支持唤醒的数字输入句柄。
 * @param [out] is_set 不得为 NULL；与 ISR 快照不同，ISR 可能已清硬件标志。
 * @return HAL_OK 或 HAL_ERR_NOT_INIT/HAL_ERR_PARAM/HAL_ERR_NOT_SUPPORTED；失败不改输出。
 */
hal_status_t hal_port_wake_irq_flag(HalPort_HandleType pin, bool *is_set);

/**
 * @brief 查询 ISR 锁存的单引脚唤醒命中位。
 * @param [in] pin 已初始化数字输入句柄。
 * @return true 表示已命中；非法、未初始化、不支持或未命中均返回 false。
 */
bool hal_port_wake_is_pending(HalPort_HandleType pin);

/**
 * @brief 清除一个引脚的 ISR 快照；不清其他引脚或改变引脚模式。
 * @param [in] pin 已初始化数字输入句柄；非法或不支持时不执行操作。
 * @note 任务上下文串行调用，依赖 hal_irq 保存/恢复屏蔽的契约。
 */
void hal_port_wake_clear(HalPort_HandleType pin);

#ifdef __cplusplus
}
#endif

#endif /* HAL_PORT_H */
