/**
 * @file hal_types.h
 * @brief 跨模块共享配置与枚举，保持无厂商头文件依赖。
 * @author  binbina
 * @version V1.0.3
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-28 | binbina | 建立修改记录（规范 8.5：存量文件首次修改时补齐，不补造历史）。本次变更：`hal_can_mb_filter_t::mask` 的告警由"芯片没有 RXIMR"改为"实测未生效、根因未定"，列出三个未排除项（地址/位布局/写序），结论待手册或厂家确认（评审 RC 的规范与证据项）；仅注释，类型布局未变 |
 * | V1.0.2 | 2026-12-15 | binbina | 精简文件说明，使用限制与排查经验归入模块文档 |
 * | V1.0.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_TYPES_H
#define HAL_TYPES_H

#include <stdint.h>
#include <stdbool.h>   /* bool — 本文件收录的结构体需要(如 hal_can_mb_cfg_t.fifo_enable) */

#ifdef __cplusplus
extern "C" {
#endif

/** @brief SPI 时钟模式(CPOL/CPHA 组合, 业界标准 0~3) @ingroup hal_spi */
typedef enum {
    HAL_SPI_MODE_0 = 0,   /**< CPOL=0, CPHA=0 — 空闲低, 上升沿采样 */
    HAL_SPI_MODE_1 = 1,   /**< CPOL=0, CPHA=1 — 空闲低, 下降沿采样 */
    HAL_SPI_MODE_2 = 2,   /**< CPOL=1, CPHA=0 — 空闲高, 下降沿采样 */
    HAL_SPI_MODE_3 = 3,   /**< CPOL=1, CPHA=1 — 空闲高, 上升沿采样 */
} hal_spi_mode_t;

/** @brief 帧宽(每帧位数) @ingroup hal_spi */
typedef enum {
    HAL_SPI_FRAME_8BIT  = 8,    /**< 8 位/帧,  缓冲区用 uint8_t  */
    HAL_SPI_FRAME_16BIT = 16,   /**< 16 位/帧, 缓冲区用 uint16_t */
    HAL_SPI_FRAME_32BIT = 32,   /**< 32 位/帧, 缓冲区用 uint32_t */
} hal_spi_frame_bits_t;

/** @brief CS(PCS) 有效电平 @ingroup hal_spi */
typedef enum {
    HAL_SPI_CS_ACTIVE_LOW  = 0,   /**< 低有效 — 多数 SPI 器件 */
    HAL_SPI_CS_ACTIVE_HIGH = 1,   /**< 高有效 */
} hal_spi_cs_polarity_t;

/** @brief 位序(先发高位还是低位) @ingroup hal_spi */
typedef enum {
    HAL_SPI_BIT_ORDER_MSB_FIRST = 0,  /**< MSB 先发 — 默认, 多数器件 */
    HAL_SPI_BIT_ORDER_LSB_FIRST = 1,  /**< LSB 先发 */
} hal_spi_bit_order_t;

/**
 * @brief SPI 通道配置
 * @details 由 cfg_spi 表提供并在 init 时传入; 应用层只接触本结构, 不接触 SDK 枚举。 @ingroup hal_spi
 */
typedef struct {
    uint32_t                baudrate;      /**< 波特率(Hz), 如 1000000UL = 1MHz */
    hal_spi_mode_t          mode;          /**< SPI 模式 0~3                    */
    hal_spi_frame_bits_t    frame_bits;    /**< 帧宽 8/16/32                    */
    uint8_t                 pcs;           /**< 片选号 0~3(对应 PCS0~PCS3)      */
    hal_spi_cs_polarity_t   cs_polarity;   /**< CS 有效电平                     */
    hal_spi_bit_order_t     bit_order;     /**< 位序 MSB/LSB first              */
} hal_spi_cfg_t;

/** @brief 波特率白名单(硬件分频可精确产生的常用速率) @ingroup hal_uart */
typedef enum {
    HAL_UART_BAUD_300    = 300,      /**< 300 bps   */
    HAL_UART_BAUD_1200   = 1200,     /**< 1200 bps  */
    HAL_UART_BAUD_2400   = 2400,     /**< 2400 bps  */
    HAL_UART_BAUD_4800   = 4800,     /**< 4800 bps  */
    HAL_UART_BAUD_9600   = 9600,     /**< 9600 bps  */
    HAL_UART_BAUD_115200 = 115200,   /**< 115200 bps(默认) */
    HAL_UART_BAUD_230400 = 230400,   /**< 230400 bps */
    HAL_UART_BAUD_460800 = 460800,   /**< 460800 bps */
    HAL_UART_BAUD_921600 = 921600,   /**< 921600 bps */
} hal_uart_baud_t;

/** @brief 接收模式 @ingroup hal_uart */
typedef enum {
    HAL_UART_RX_MODE_INTERRUPT = 0,  /**< 中断接收(当前唯一实现) */
} hal_uart_rx_mode_t;

/** @brief 硬件流控 @ingroup hal_uart */
typedef enum {
    HAL_UART_FLOW_NONE    = 0,       /**< 无流控(当前唯一实现) */
    HAL_UART_FLOW_RTS_CTS = 1,       /**< RTS/CTS 硬件流控(预留) */
} hal_uart_flow_t;

/** @brief UART 通道配置 @ingroup hal_uart */
typedef struct {
    hal_uart_baud_t    baud;      /**< 波特率, 见 @ref hal_uart_baud_t */
    hal_uart_rx_mode_t rx_mode;   /**< 接收模式 */
    hal_uart_flow_t    flow;      /**< 硬件流控 */
    uint8_t            lin;       /**< 0=普通 UART, 1=LIN 模式 */
} hal_uart_cfg_t;

/** @brief MCU 中断 ID（cfg_irq 表用）— ★ 平台契约，非平台无关类型 */
typedef enum {
    HAL_IRQ_CAN0_MB0_15 = 0,  /**< CAN0 报文缓冲 MB0~15 合并中断 */
    HAL_IRQ_CAN0_BUS,         /**< CAN0 总线/状态合并中断 */
    HAL_IRQ_CAN1_MB0_15,      /**< CAN1 报文缓冲 MB0~15 合并中断 */
    HAL_IRQ_CAN1_BUS,         /**< CAN1 总线/状态合并中断 */
    HAL_IRQ_CAN2_MB0_15,      /**< CAN2 报文缓冲 MB0~15 合并中断 */
    HAL_IRQ_CAN2_BUS,         /**< CAN2 总线/状态合并中断 */
    HAL_IRQ_CAN3_MB0_15,      /**< CAN3 报文缓冲 MB0~15 合并中断 */
    HAL_IRQ_CAN3_BUS,         /**< CAN3 总线/状态合并中断 */
    HAL_IRQ_ADC0,             /**< ADC0 转换完成 */
    HAL_IRQ_ADC1,             /**< ADC1 转换完成 */
    HAL_IRQ_CMU_PLL,          /**< CMU PLL 时钟监测告警 */
    HAL_IRQ_CMU_FIRC,         /**< CMU FIRC 时钟监测告警 */
    HAL_IRQ_CMU_SOSC,         /**< CMU SOSC 时钟监测告警 */
    HAL_IRQ_PDB0,             /**< PDB0 触发 */
    HAL_IRQ_PDB1,             /**< PDB1 触发 */
    HAL_IRQ_UART0_RXTX,       /**< UART0 收发 */
    HAL_IRQ_UART1_RXTX,       /**< UART1 收发 */
    HAL_IRQ_UART2_RXTX,       /**< UART2 收发 */
    HAL_IRQ_UART3_RXTX,       /**< UART3 收发 */

    HAL_IRQ_CAN0_ERR,         /**< CAN0 总线错误(bit/stuff/crc/form/ack) */
    HAL_IRQ_CAN1_ERR,         /**< CAN1 总线错误 */
    HAL_IRQ_CAN2_ERR,         /**< CAN2 总线错误 */

    HAL_IRQ_PORTA,            /**< PORTA 引脚中断（PORTA_IRQn=53，休眠唤醒） */

    HAL_IRQ_ID_NUM            /**< 枚举总数(须与 cfg_irq 表项数一致) */
} hal_irq_id_t;

/** @brief ADC 物理通道描述符 */
typedef struct hal_adc_ch {
    uint8_t     instance;     /**< ADC 实例: 0=ADC0, 1=ADC1 */
    uint8_t     channel_phys; /**< 物理输入通道号(写入 ADCH), 用于配置 */
    float       vref;         /**< 参考电压(V); cfg_adc 填 CFG_ADC_VREF */
    const char *name;
} hal_adc_ch_t;

/** @brief PWM 通道配置描述符 */
typedef struct hal_pwm_ch_cfg {
    uint8_t     instance;   /**< PWMLITE 实例号 0~4 (时钟门 HAL_CLOCK_PWMLITE0~4) */
    uint8_t     channel;    /**< 实例内通道号 0~7 (PWMLITE_CHANNEL_NUM=8) */
    uint8_t     pad;        /**< 输出 pad 功能号, 对应 PWMLITEDRV_MUX_PAD_PWM0~7 */
    uint32_t    freq_hz;    /**< 默认频率(Hz), 实例级——同实例各通道必须一致 */
    uint16_t    duty_init;  /**< 初始占空比 permil(0~1000), 安全态填 0 */
    const char *name;       /**< 调试名, 如 "LIGHT_POS_L" */
} hal_pwm_ch_cfg_t;

/** @brief CAN 帧 ID 类型 @ingroup hal_can */
typedef enum {
    HAL_CAN_ID_STD = 0,   /**< 标准帧(11 位 ID) */
    HAL_CAN_ID_EXT = 1,   /**< 扩展帧(29 位 ID) */
} hal_can_id_type_t;

/**
 * @brief RX 邮箱滤波表项(每项 = 一个 RX 邮箱, 由 cfg 静态配置)
 * @details 本结构是验收掩码语义（上层直觉）：bit=1 要求该位与预置 ID 匹配， bit=0 表示该位无关 —— mask=0 即全收不过滤（帧类型由 IDE 自动匹配）。
 */
typedef struct {
    uint32_t          id;      /**< 预置 ID(11 位或 29 位, 与 mask 配合过滤) */
    uint32_t          mask;
    hal_can_id_type_t id_type; /**< 该邮箱接收的帧类型: 标准帧/扩展帧 */
} hal_can_mb_filter_t;

/** @brief 每通道 MB/FIFO 配置(数据驱动, 由 cfg 提供) */
typedef struct hal_can_mb_cfg {
    const hal_can_mb_filter_t *rx_filter;   /**< RX 滤波表(第 i 项 = MB_i, 不得为 NULL) */
    uint8_t  rx_filter_num;   /**< RX 滤波表项数 = RX 邮箱总数（**上限由本实例的 `CAN_RX_MB_LIMIT` 收窄**，另留 2 个给 TX） */
    bool     fifo_enable;     /**< 是否用硬件 FIFO(替代 MB 接收) */
    uint8_t  tx_mb_num;       /**< 发送邮箱数(常规 2, 双缓冲) */
    uint32_t baudrate;        /**< 波特率(如 500000) */
} hal_can_mb_cfg_t;

/* Port 唤醒边沿属于跨模块纯数据契约，配置表可直接使用而无需引入模块实现接口。 */

/** @brief Port 休眠唤醒的触发边沿/电平 */
typedef enum {
    HAL_PORT_WAKE_RISING  = 0,  /**< 上升沿 */
    HAL_PORT_WAKE_FALLING = 1,  /**< 下降沿（**低有效按键用这个**：按下瞬间触发） */
    HAL_PORT_WAKE_BOTH    = 2,  /**< 双边沿 */
    HAL_PORT_WAKE_LOW     = 3,  /**< 低电平 */
    HAL_PORT_WAKE_HIGH    = 4   /**< 高电平 */
} HalPort_WakeEdgeType;

#ifdef __cplusplus
}
#endif

#endif /* HAL_TYPES_H */
