/**
 * @version V1.0.1
 * @file    hal_port_cvm014x.c
 * @brief   CVM014x 引脚配置与 PORTA 唤醒后端
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_port_internal.h"
#include "hal_irq.h"             /* 唤醒中断的 NVIC 使能（按 cfg 契约 ID，见 HAL_PORT_WAKE 节） */
#include "drivers/pins/pins_drv.h"
#include "drivers/cpu/cva/CVM014x.h"
#include "reg/port_reg.h"

#include <stddef.h>

#define HAL_PORT_PORT_MAX  (5U)   /* PTA~PTE */

/* 端口对象表 — 静态绑定, 不依赖 McuType 全局对象 */
static PinsDrvType s_port_obj[HAL_PORT_PORT_MAX];
static uint8_t     s_port_inited[HAL_PORT_PORT_MAX];

/**
 * @brief 惰性初始化指定端口的 PinsDrv 对象
 * @param port 端口索引（0~4，对应 PTA~PTE）
 */
static void port_bind(uint8_t port)
{
    static const struct
    {
        PortRegType  *port;   /**< PORT 寄存器基址 */
        GpioRegType  *gpio;   /**< GPIO 寄存器基址 */
    } port_map[HAL_PORT_PORT_MAX] =
    {
        { PORTA, GPIOA },
        { PORTB, GPIOB },
        { PORTC, GPIOC },
        { PORTD, GPIOD },
        { PORTE, GPIOE },
    };

    if (port < HAL_PORT_PORT_MAX) {
        if (s_port_inited[port] == 0U) {
            PinsDrv_Init(&s_port_obj[port], port_map[port].port,
                         port_map[port].gpio);
            s_port_inited[port] = 1U;
        }
    }
}

/**
 * @brief 获取端口对象（未初始化则先绑定）
 * @param port 端口索引（0~4）
 * @return 端口对象指针；越界返回 NULL
 */
static PinsDrvType *port_get(uint8_t port)
{
    if (port < HAL_PORT_PORT_MAX) {
        port_bind(port);
        return &s_port_obj[port];
    }
    return NULL;
}

/**
 * @brief 解析 bind 字符串为端口/引脚号
 * @param bind 输入字符串，形如 "PTD0" 或 "PD0"
 * @param [out] port 解析出的端口索引（0~4）
 * @param [out] pin 解析出的引脚号（0~31）
 * @return true=解析成功；false=格式非法或参数为空
 * @note 仅接受 P[A-E][0-31]；至少一位数字（m1），累加前防溢出（m2）。
 */
static bool parse_bind(const char *bind, uint8_t *port, uint8_t *pin)
{
    const char *p;
    unsigned int n = 0U;
    bool has_digit = false;

    if ((bind == NULL) || (port == NULL) || (pin == NULL)) {
        return false;
    }
    if (bind[0] != 'P') {
        return false;
    }

    p = bind + 1;
    if (*p == 'T') {
        p++;   /* 兼容 "PTA5" 与 "PA5" */
    }
    if ((*p < 'A') || (*p > 'E')) {
        return false;
    }
    *port = (uint8_t)(*p - 'A');
    p++;

    /* 累加前检查溢出: n * 10 + digit 不超 31 (m2) */
    while ((*p >= '0') && (*p <= '9')) {
        unsigned int digit = (unsigned int)(*p - '0');

        if (n > (31U - digit) / 10U) {
            return false;
        }
        n = n * 10U + digit;
        has_digit = true;
        p++;
    }
    if (!has_digit || (*p != '\0')) {
        return false;   /* 至少一位数字 (m1) */
    }

    *pin = (uint8_t)n;
    return true;
}

/**
 * @brief 配置引脚开漏使能（集中封装，仅此一处访问 PCR ODE 位）
 * @param obj PinsDrv 对象
 * @param pin 引脚号
 * @param enable 非 0 打开开漏，0 关闭
 */
static void set_open_drain(PinsDrvType *obj, uint32_t pin, uint8_t enable)
{
    PortReg_SetPcrOde(obj->port, pin, enable);
}

/**
 * @brief HAL 模式 → SDK 引脚复用选择
 * @param m HAL GPIO 模式
 * @param afx 复用功能号（复用/模拟输出时生效）
 * @return SDK 复用选择值
 */
static PinsDrv_MuxType to_pinmux(HalPort_ModeType m, uint8_t afx)
{
    if (hal_port_mode_is_af(m) || m == HAL_PORT_AOUT) {
        return (PinsDrv_MuxType)afx;   /* 复用/模拟输出: 由 alt 指定 */
    }
    if (m == HAL_PORT_AIN) {
        return PINSDRV_PIN_DISABLED;   /* 模拟输入: 禁用数字功能 */
    }
    return PINSDRV_MUX_AS_GPIO;
}

/**
 * @brief HAL 模式 → SDK 上下拉选择
 * @param mode HAL 引脚模式
 * @return SDK 上下拉模式
 */
static PinsDrv_InternalPullModeType to_pull(HalPort_ModeType mode)
{
    PinsDrv_InternalPullModeType pull = PINSDRV_INTERNAL_NO_PULL;

    switch (mode) {
    case HAL_PORT_IPD:
    case HAL_PORT_QPD:
    case HAL_PORT_QP1:
        pull = PINSDRV_INTERNAL_PULL_DOWN;
        break;
    case HAL_PORT_IPU:
    case HAL_PORT_QPU:
    case HAL_PORT_QP0:
        pull = PINSDRV_INTERNAL_PULL_UP;
        break;
    default:
        break;
    }
    return pull;
}

/* Port平台配置实现 */
/**
 * @brief onchip GPIO 平台初始化（端口时钟已由启动阶段打开，此处无操作）
 * @return HAL_OK
 */
hal_status_t hal_port_onchip_init(void)
{
    /* 端口时钟由系统启动阶段打开, 此处无操作 */
    return HAL_OK;
}

hal_status_t hal_port_onchip_resolve(const HalPort_PinType *pin, HalPort_LocationType *location)
{
    if ((pin == NULL) || (location == NULL) ||
        ((uint32_t)pin->mode >= (uint32_t)HAL_PORT_MODE_COUNT) ||
        (!parse_bind(pin->bind, &location->port, &location->pin))) {
        return HAL_ERR_PARAM;
    }
    if ((pin->xcfg != 0U) ||
        ((hal_port_mode_is_af(pin->mode) || (pin->mode == HAL_PORT_AOUT)) && (pin->alt > 7U))) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    return HAL_OK;
}

/**
 * @brief 配置单个 onchip 引脚（复用/上下拉/开漏/方向/初始电平）
 * @param e 引脚描述符
 * @param [out] port 解析出的端口索引
 * @param [out] pin 解析出的引脚号
 * @return HAL_OK 配置成功
 * @retval HAL_ERR_PARAM 描述符为空、bind 非法或端口越界
 * @retval HAL_ERR_NOT_SUPPORTED 模式枚举未覆盖
 */
hal_status_t hal_port_onchip_cfg(const HalPort_PinType *e,
                                 uint8_t *port, uint8_t *pin)
{
    PinsDrvType *obj;
    int olvl = -1;

    HalPort_LocationType location;
    hal_status_t rc;
    if ((port == NULL) || (pin == NULL)) {
        return HAL_ERR_PARAM;
    }
    rc = hal_port_onchip_resolve(e, &location);
    if (rc != HAL_OK) {
        return rc;
    }
    *port = location.port;
    *pin = location.pin;

    obj = port_get(*port);
    if (obj == NULL) {
        return HAL_ERR_PARAM;
    }

    PinsDrv_SetMuxModeSel(obj, *pin, to_pinmux(e->mode, e->alt));

    PinsDrv_SetPullSel(obj, *pin, to_pull(e->mode));

    switch (e->mode) {
    case HAL_PORT_AIN:
    case HAL_PORT_AOUT:
    case HAL_PORT_AFIN:
        break;   /* 输入/模拟方向由外设决定 */

    case HAL_PORT_DIN:
    case HAL_PORT_IPD:
    case HAL_PORT_QPD:
    case HAL_PORT_QP1:
    case HAL_PORT_IPU:
    case HAL_PORT_QPU:
    case HAL_PORT_QP0:
        set_open_drain(obj, *pin, 0U);     /* 输入模式关开漏 */
        PinsDrv_SetPinDirection(obj, *pin, 0U);   /* 输入 */
        break;

    case HAL_PORT_PP0:
    case HAL_PORT_PP1:
        set_open_drain(obj, *pin, 0U);     /* 推挽: 显式关开漏 (M4) */
        olvl = (e->mode == HAL_PORT_PP1) ? 1 : 0;
        break;

    case HAL_PORT_OD0:
    case HAL_PORT_OD1:
        set_open_drain(obj, *pin, 1U);     /* 开漏: 显式打开 */
        olvl = (e->mode == HAL_PORT_OD1) ? 1 : 0;
        break;

    case HAL_PORT_AFPP:
        set_open_drain(obj, *pin, 0U);     /* 复用推挽: 关开漏 */
        break;

    case HAL_PORT_AFOD:
        set_open_drain(obj, *pin, 1U);     /* 复用开漏: 打开 */
        break;

    default:
        return HAL_ERR_NOT_SUPPORTED;
    }

    /* 输出模式: 先写安全初始值, 再切方向(避免上电毛刺) */
    if (olvl >= 0) {
        PinsDrv_WritePin(obj, *pin, (olvl != 0) ? 1U : 0U);
        PinsDrv_SetPinDirection(obj, *pin, 1U);   /* 输出 */
    }

    return HAL_OK;
}

/** @brief `PORTA_Handler` 对应的端口索引（CVM014x 上 0 = PORTA） */
#define HAL_PORT_WAKE_PORT  (0U)

/** @brief 已注册为唤醒源的引脚位图（每端口 32 位，位 = 引脚号） */
static volatile uint32_t s_wake_reg[HAL_PORT_PORT_MAX];
/** @brief 唤醒命中快照（仅 ISR 写；软件读后由 hal_port_onchip_wake_clear 清） */
static volatile uint32_t s_wake_hit[HAL_PORT_PORT_MAX];

/**
 * @brief HAL 唤醒边沿 → SDK 引脚中断配置
 * @param edge HAL 边沿枚举
 * @return SDK 中断配置值
 * @pre edge 已由公开入口校验，不允许用默认分支代替参数检查。
 */
static PinsDrv_InterruptConfigType to_int_sel(HalPort_WakeEdgeType edge)
{
    PinsDrv_InterruptConfigType selection = PINSDRV_INT_FALLING_EDGE;

    switch (edge) {
    case HAL_PORT_WAKE_RISING:
        selection = PINSDRV_INT_RISING_EDGE;
        break;
    case HAL_PORT_WAKE_BOTH:
        selection = PINSDRV_INT_EITHER_EDGE;
        break;
    case HAL_PORT_WAKE_LOW:
        selection = PINSDRV_INT_LOGIC_ZERO;
        break;
    case HAL_PORT_WAKE_HIGH:
        selection = PINSDRV_INT_LOGIC_ONE;
        break;
    case HAL_PORT_WAKE_FALLING:
        break;
    default:
        /* 公开入口已拒绝非法枚举；此默认值只用于封闭 switch。 */
        break;
    }
    return selection;
}

/** @brief 快照本端口已注册唤醒脚的 ISF，清标志并关本线（仅 ISR 调用） */
static void wake_snapshot(uint8_t port)
{
    PinsDrvType *obj;
    uint32_t     mask;
    uint8_t      i;

    if (port >= HAL_PORT_PORT_MAX) {
        return;
    }
    obj  = port_get(port);
    mask = s_wake_reg[port];
    if ((obj == NULL) || (mask == 0UL)) {
        return;
    }

    for (i = 0U; i < 32U; i++) {
        if ((mask & (1UL << i)) != 0UL) {
            if (PortReg_GetPcrIsf(obj->port, (uint32_t)i) != 0U) {
                s_wake_hit[port] |= (1UL << i);
                PortReg_SetPcrIsf(obj->port, (uint32_t)i, 1U);   /* 写 1 清 ISF */
            }
        }
    }

    hal_irq_disable_id(HAL_IRQ_PORTA);
}

/**
 * @brief PORTA 唤醒中断：记录注册引脚快照、清硬件标志并禁能一次性中断。
 * @note 仅操作已注册唤醒位，其他引脚标志保留。向量名必须与厂商启动文件 startup_M014x.S 的 PORTA_Handler 一致，否则不能覆盖弱默认处理器。
 */
void PORTA_Handler(void)
{
    wake_snapshot(HAL_PORT_WAKE_PORT);
}

/**
 * @brief 配置引脚为休眠唤醒源（见 hal_port.h 接口契约）
 * @param e 引脚描述符（须 onchip）
 * @param edge 触发边沿/电平
 * @return HAL_OK / HAL_ERR_PARAM
 */
hal_status_t hal_port_onchip_wake_enable(const HalPort_PinType *e, HalPort_WakeEdgeType edge)
{
    uint8_t      port = 0U;
    uint8_t      pin  = 0U;
    PinsDrvType *obj;

    if ((e == NULL) ||
        ((uint32_t)edge > (uint32_t)HAL_PORT_WAKE_HIGH)) {
        return HAL_ERR_PARAM;
    }
    if ((!parse_bind(e->bind, &port, &pin)) || (port != HAL_PORT_WAKE_PORT)) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    /* 借 onchip 配置顺带把引脚拉回 cfg 定义的输入/上拉态（休眠前正需要这个） */
    if (hal_port_onchip_cfg(e, &port, &pin) != HAL_OK) {
        return HAL_ERR_PARAM;
    }
    obj = port_get(port);
    if (obj == NULL) {
        return HAL_ERR_PARAM;
    }

    hal_irq_critical_enter();
    PinsDrv_SetPinIntSel(obj, (uint32_t)pin, to_int_sel(edge));

    PortReg_SetPcrIsf(obj->port, (uint32_t)pin, 1U);

    s_wake_reg[port] |= (1UL << pin);
    s_wake_hit[port] &= ~(1UL << pin);

    hal_irq_clear_pending_id(HAL_IRQ_PORTA);
    hal_irq_enable_id(HAL_IRQ_PORTA);
    hal_irq_critical_exit();
    return HAL_OK;
}

/**
 * @brief 读回引脚的唤醒中断配置（见 hal_port.h 接口契约）
 * @param e 引脚描述符
 * @param irq_cfg 输出：`PCR[n].IRQ_CFG` 原值
 * @return HAL_OK / HAL_ERR_PARAM
 */
hal_status_t hal_port_onchip_wake_int_cfg(const HalPort_PinType *e, uint8_t *irq_cfg)
{
    uint8_t      port = 0U;
    uint8_t      pin  = 0U;
    PinsDrvType *obj;

    if ((e == NULL) || (irq_cfg == NULL) || (!parse_bind(e->bind, &port, &pin))) {
        return HAL_ERR_PARAM;
    }
    if (port != HAL_PORT_WAKE_PORT) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    obj = port_get(port);
    if (obj == NULL) {
        return HAL_ERR_PARAM;
    }

    *irq_cfg = PortReg_GetPcrIrqCfg(obj->port, (uint32_t)pin);
    return HAL_OK;
}

/**
 * @brief 读引脚原始中断标志（见 hal_port.h 接口契约）
 * @param e 引脚描述符
 * @param set 输出：`PCR[n].ISF` 是否为 1
 * @return HAL_OK / HAL_ERR_PARAM
 */
hal_status_t hal_port_onchip_wake_irq_flag(const HalPort_PinType *e, bool *set)
{
    uint8_t      port = 0U;
    uint8_t      pin  = 0U;
    PinsDrvType *obj;

    if ((e == NULL) || (set == NULL) || (!parse_bind(e->bind, &port, &pin))) {
        return HAL_ERR_PARAM;
    }
    if (port != HAL_PORT_WAKE_PORT) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    obj = port_get(port);
    if (obj == NULL) {
        return HAL_ERR_PARAM;
    }

    *set = (PortReg_GetPcrIsf(obj->port, (uint32_t)pin) != 0U);
    return HAL_OK;
}

/**
 * @brief 取消引脚的唤醒能力（见 hal_port.h 接口契约）
 * @param e 引脚描述符
 * @return HAL_OK / HAL_ERR_PARAM
 */
hal_status_t hal_port_onchip_wake_disable(const HalPort_PinType *e)
{
    uint8_t      port = 0U;
    uint8_t      pin  = 0U;
    PinsDrvType *obj;

    if ((e == NULL) || (!parse_bind(e->bind, &port, &pin))) {
        return HAL_ERR_PARAM;
    }
    if (port != HAL_PORT_WAKE_PORT) {
        return HAL_ERR_NOT_SUPPORTED;
    }
    obj = port_get(port);
    if (obj == NULL) {
        return HAL_ERR_PARAM;
    }

    hal_irq_critical_enter();
    PinsDrv_SetPinIntSel(obj, (uint32_t)pin, PINSDRV_DMA_INT_DISABLED);
    PortReg_SetPcrIsf(obj->port, (uint32_t)pin, 1U);   /* 清残留标志 */
    s_wake_reg[port] &= ~(1UL << pin);
    s_wake_hit[port] &= ~(1UL << pin);

    if (s_wake_reg[port] == 0UL) {
        hal_irq_disable_id(HAL_IRQ_PORTA);   /* 本端口再无唤醒脚 ⇒ 关本线 */
    }
    hal_irq_critical_exit();
    return HAL_OK;
}

/**
 * @brief 查询引脚是否命中了本次唤醒（读 ISR 快照）
 * @param e 引脚描述符
 * @return true=命中；false=未命中或参数非法
 */
bool hal_port_onchip_wake_is_pending(const HalPort_PinType *e)
{
    uint8_t port = 0U;
    uint8_t pin  = 0U;

    if ((e == NULL) || (!parse_bind(e->bind, &port, &pin))) {
        return false;
    }
    if (port != HAL_PORT_WAKE_PORT) {
        return false;
    }
    return ((s_wake_hit[port] & (1UL << pin)) != 0UL);
}

/**
 * @brief 清除引脚的唤醒快照位
 * @param e 引脚描述符
 */
void hal_port_onchip_wake_clear(const HalPort_PinType *e)
{
    uint8_t port = 0U;
    uint8_t pin  = 0U;

    if ((e == NULL) || (!parse_bind(e->bind, &port, &pin))) {
        return;
    }
    if (port != HAL_PORT_WAKE_PORT) {
        return;
    }
    hal_irq_critical_enter();
    s_wake_hit[port] &= ~(1UL << pin);
    hal_irq_critical_exit();
}

