/**
 * @file    cfg_io.h
 * @brief   本地 I/O 三表：物理资源 / 物理路径 / 逻辑信号
 *
 * @details 依 [IO绑定与IoHwAb-RTE](../../../../doc/bcm_frame/10-设计/IO绑定与IoHwAb-RTE.md) §3 与
 *          [T29a](../../../../doc/bcm_frame/10-设计/T29a-本地IO与RTE后端.md) §6：
 *
 *          - @ref cfg_io_resource_t  板级物理资源（一块板一份）：引脚 / ADC 通道 / 器件能力
 *          - @ref cfg_io_route_t     物理路径（路径类型 + 资源引用）；T29b 加 MUX/扩展器时**只加行**
 *          - @ref cfg_io_signal_t    **产品**绑定（同板可换产品）：极性/去抖/标定/周期/恢复策略
 *
 * @section CFG_IO_WHY3 为什么是三张表而不是两张
 *          去抖、周期、标定是**产品特性**而不是板级特性：同一组引脚，A 产品要 20 ms 去抖、
 *          B 产品要 50 ms。若把它们写在"端点"（板级）上，同一块板就跑不了两个产品。
 *          T29a 草案曾想合并 resources+routes，被评审否决 —— DIRECT 路径下确实"一信号一路径"，
 *          但结构正确比行数漂亮重要。
 *
 * @section CFG_IO_PURE cfg 层边界
 *          本文件与 `cfg_io.c` **只有表 + 只读访问器**，没有任何换算/查找/调度逻辑。
 *          去抖、标定、质量判定全部在 `src/bsw/io/iohwab/`。
 *
 * @section CFG_IO_EVK EVK 配置的诚实边界
 *          板上 LED 是**无反馈推挽脚**（`CFG_IO_CAP_*` 不含诊断位），所以本表里
 *          `diag_faults = 0`、`recovery_policy = NONE`。**不得**为了"看起来支持"而填写诊断能力：
 *          `IoHwAb_Init` 会校验"要求 ⊆ 能力"，填了就直接拒绝启动。
 *          正式板（有电流反馈）到位后只改本表，不改代码。
 *
 * @author  binbina
 * @version V1.3.0
 *
 * @ingroup cfg_periph
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-29 | binbina | 首版：三表（资源/路径/信号）+ 三个只读访问器；EVK 7 个逻辑信号（按键×3、电位计、RGB×3） |
 * | V1.1.0 | 2026-10-30 | binbina | T36：新增 MUX_DIN/MUX_AIN 路径、route 拆 `device/channel`、RS2260 组/片表与 INH 模式、两个访问器 |
 * | V1.2.0 | 2026-10-30 | binbina | T37：新增 EXP 资源/路径、扩展器表与访问器（EVK 零实例） |
 * | V1.3.0 | 2026-10-30 | binbina | 扩展器表加 `kind`（PCA9555/TCA9539）与 `ext_pull`：同寄存器映射、**不同开路诊断能力** |
 */
#ifndef CFG_IO_H
#define CFG_IO_H

#include <stdint.h>

#include "hal_fwd.h"      /* HalPort_HandleType */
#include "hal_port.h"
#include "autoconf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── 资源类型 ─────────────────────────────────────────────── */
#define CFG_IO_RES_PIN       (0U)   /**< MCU 引脚（DIRECT_DIN/DOUT） */
#define CFG_IO_RES_ADC       (1U)   /**< ADC 实例 + 物理通道（DIRECT_AIN） */
#define CFG_IO_RES_EXP       (2U)   /**< 扩展器位：instance=扩展器下标，phys_ch=位号 0~15 */

/* ── 资源能力位（"硬件**能**做什么"，与产品"**要求**什么"分开）──────────────── */
#define CFG_IO_CAP_DI        (1U << 0)  /**< 可作数字输入 */
#define CFG_IO_CAP_DO        (1U << 1)  /**< 可作数字输出 */
#define CFG_IO_CAP_AI        (1U << 2)  /**< 可作模拟输入 */
#define CFG_IO_CAP_DIAG_SHORT (1U << 3) /**< 具备对地短路检测硬件（电流/电压反馈） */
#define CFG_IO_CAP_DIAG_OPEN  (1U << 4) /**< 具备开路/掉灯检测硬件 */

/* ── 路径类型（T29a 三种 + T36 两种；MUX 受合同 3 白名单约束）──────────── */
#define CFG_IO_PATH_DIRECT_DIN   (0U)   /**< 高低有效 → MCU Dio 输入 */
#define CFG_IO_PATH_DIRECT_AIN   (1U)   /**< 模拟 → MCU ADC */
#define CFG_IO_PATH_DIRECT_DOUT  (2U)   /**< MCU Dio 输出 */
#define CFG_IO_PATH_MUX_DIN      (3U)   /**< 选择器 → COM → MCU Dio（数字判断） */
#define CFG_IO_PATH_MUX_AIN      (4U)   /**< 选择器 → COM → MCU ADC（模拟量） */
#define CFG_IO_PATH_EXP_DIN      (5U)   /**< 扩展器输入位（I²C 批读） */
#define CFG_IO_PATH_EXP_DOUT     (6U)   /**< 扩展器输出位（影子 + 掩码写） */

/** @brief 无器件引用（DIRECT 路径的 route.device 取值） */
#define CFG_IO_DEVICE_NONE       (0xFFFFU)

/* ── INH（选择器使能脚）接法 ─────────────────────────────── */
#define CFG_IO_INH_TIED     (0U)   /**< 硬接 GND：软件无控制，常使能 */
#define CFG_IO_INH_PER_CHIP (1U)   /**< 逐片独立 IO：片表 inh 可空（该片硬接）或非空 */
#define CFG_IO_INH_GROUP    (2U)   /**< 同组共用一根：只用组表 inh */

/* ── 逻辑信号方向 ─────────────────────────────────────────── */
#define CFG_IO_DIR_DI        (0U)   /**< 数字输入 */
#define CFG_IO_DIR_DO        (1U)   /**< 数字输出 */
#define CFG_IO_DIR_AI        (2U)   /**< 模拟输入 */

/* ── 数据种类（值域与 rte_port_kind_t 对齐，在 iohwab.c 里做 _Static_assert）── */
#define CFG_IO_KIND_BOOL       (1U) /**< 0/1 */
#define CFG_IO_KIND_PHYS_MILLI (4U) /**< 物理量 ×1000 */

/* ── 恢复策略（逐信号；功能规范里实际有三种，不能归纳成一条）── */
#define CFG_IO_RECOV_NONE         (0U) /**< 不恢复：保护后保持到重新初始化 */
#define CFG_IO_RECOV_AUTO_CLEAR   (1U) /**< 故障消失即恢复（p45 §6.9.2 掉灯） */
#define CFG_IO_RECOV_INPUT_EDGE   (2U) /**< 输入 ON→OFF→ON（p45 §6.9.1 转向灯短路） */
#define CFG_IO_RECOV_POWER_CYCLE  (3U) /**< 电源档位 OFF→非 OFF（p61 §13.5.1 昼行灯短路） */
#define CFG_IO_RECOV_NEXT_REQUEST (4U) /**< 下次点亮条件满足（p61 §13.5.2 后雾灯开路） */

/* ── 诊断动作（逐故障，两类反应相反）──────────────────────── */
#define CFG_IO_DIAG_KEEP        (0U)   /**< 保持输出继续执行（开路/掉灯，p45 §6.9.2） */
#define CFG_IO_DIAG_FORCE_SAFE  (1U)   /**< 强制写安全值并闭锁（对地短路，p45 §6.9.1） */

/* ── 工程量基准单位 ───────────────────────────────────────── */
#define CFG_IO_UNIT_NONE     (0U)   /**< 无单位（数字量） */
#define CFG_IO_UNIT_V        (1U)   /**< 伏：PHYS_MILLI = V×1000（如 2.499 V → 2499） */
#define CFG_IO_UNIT_MV       (2U)   /**< 毫伏：PHYS_MILLI = mV×1000（满量程 5 000 000） */

/**
 * @brief 一条物理资源（板级；一块板一份）
 * @note  `pin` 在 @ref CFG_IO_RES_ADC 时为 NULL；ADC 用 @ref instance + @ref phys_ch。
 */
typedef struct {
    const char       *name;       /**< 诊断名（如 "PTA12" / "ADC0_SE12"） */
    uint8_t           type;       /**< @ref CFG_IO_RES_PIN / @ref CFG_IO_RES_ADC */
    uint8_t           capability; /**< @ref CFG_IO_CAP_DI 等能力的按位或 */
    uint8_t           instance;   /**< ADC 实例号（PIN 时填 0） */
    uint8_t           phys_ch;    /**< ADC 物理通道（PIN 时填 0） */
    HalPort_HandleType pin;       /**< 引脚句柄（`&port_XXX`）；ADC 时为 NULL */
} cfg_io_resource_t;

/**
 * @brief 一条物理路径（资源引用 + 路径类型 + 可选器件/通道）
 *
 * @note  DIRECT 路径：@ref device 必须为 @ref CFG_IO_DEVICE_NONE、@ref channel 为 0。
 * @note  MUX 路径：@ref resource 指向 **COM 端点**；@ref device 指向
 *        @ref cfg_io_mux_chip_t 下标；@ref channel 为 0~7。
 * @warning `device` 与 `channel` 是两个语义不同的字段，**禁止**再打包回一个字节
 *          （合同 8.5；位打包会让校验规则无法分别表达）。
 */
typedef struct {
    uint16_t resource;  /**< @ref cfg_io_resource_t 下标（DIRECT：端点；MUX：COM 端点） */
    uint16_t device;    /**< MUX：片下标；DIRECT：@ref CFG_IO_DEVICE_NONE */
    uint8_t  path;      /**< @ref CFG_IO_PATH_DIRECT_DIN 等 */
    uint8_t  channel;   /**< MUX：0~7；DIRECT：0 */
} cfg_io_route_t;

/* ── 扩展器型号（寄存器映射相同，**电气不同**）──────────────────
 *
 * | 项 | PCA9555 | TCA9539 |
 * |---|---|---|
 * | 寄存器映射 / POR 默认 | 0x00~0x07，输出=0xFFFF、方向=0xFFFF、极性=0 | **相同** |
 * | IO 内部上拉 | 有（≈100 kΩ） | **没有** |
 * | 悬空输入读到什么 | 稳定高 | **不确定**（取决于外部泄漏与耦合） |
 *
 * 结论：**同一份寄存器驱动**，但"开路诊断"能力不同 —— 靠"悬空读高"判断开路，
 * 在 TCA9539 上必须板级有外部上拉才行。软件不得替硬件许诺。
 */
#define CFG_IO_EXP_PCA9555    (0U)  /**< NXP PCA9555 / TI PCA9555：IO 有内部上拉 */
#define CFG_IO_EXP_TCA9539    (1U)  /**< TI TCA9539：IO **无**内部上拉 */

/**
 * @brief 一个 I²C 扩展器实例（PCA9555/TCA9539 族；板级）
 * @note  @ref out_mask 决定方向：1=输出、0=输入；初始化时先写安全锁存再开放输出方向。
 * @warning @ref kind 与 @ref ext_pull 一起决定"能不能做开路诊断"：
 *          `TCA9539 + ext_pull==0` 时，**不得**给该实例的输入端声明
 *          @ref CFG_IO_CAP_DIAG_OPEN（cfgcheck R36 与 `IoHwAb_Init` 都会拒绝）。
 */
typedef struct {
    const char *name;      /**< 诊断名 */
    uint8_t     bus;       /**< I²C 实例号（hal_i2c 对象下标） */
    uint8_t     addr7;     /**< 7 bit 从地址 */
    uint16_t    out_init;  /**< 上电安全输出锁存值（按位，1=高） */
    uint16_t    out_mask;  /**< 输出位掩码（1=输出） */
    uint8_t     kind;      /**< @ref CFG_IO_EXP_PCA9555 / @ref CFG_IO_EXP_TCA9539 */
    uint8_t     ext_pull;  /**< 1 = 该片 IO 在板上有外部上拉（否则 TCA9539 不能靠悬空判开路） */
} cfg_io_expander_t;

/**
 * @brief 一个 RS2260 组（共享同一组 A/B/C 的 1~N 片）
 *
 * @note  T36 §8.1：组持地址脚与 INH 策略，片持 COM；独占粒度是**组**。
 * @warning 不变量 I1~I8（T36 §8.2）由 cfgcheck 与 `rs2260_init` 双查：
 *          片区间连续不重叠、`chip.group` 反向一致、ABC 物理互异且不与业务输出冲突。
 */
typedef struct {
    const char       *name;        /**< 组名（诊断用） */
    HalPort_HandleType addr_a;     /**< 地址 A（LSB），必须为已配置数字输出 */
    HalPort_HandleType addr_b;     /**< 地址 B */
    HalPort_HandleType addr_c;     /**< 地址 C（MSB） */
    HalPort_HandleType inh;        /**< GROUP 模式的组共用使能脚；其它模式必须 NULL */
    uint16_t          settle_us;   /**< 组级稳定时间（>0） */
    uint8_t           inh_mode;    /**< @ref CFG_IO_INH_TIED 等 */
    uint8_t           chan_mask;   /**< 实际使用通道位图（非 0；=路由并集） */
    uint8_t           chip_first;  /**< 本组首片在 chips[] 的**全局**下标 */
    uint8_t           chip_num;    /**< 1..CFG_IO_MUX_CHIP_MAX_PER_GROUP */
} cfg_io_mux_group_t;

/**
 * @brief 一颗 RS2260 片（组内成员 + COM 端点）
 * @note  @ref com_resource 指向 `cfg_io_resource_t`；数字 COM 必须是 PIN，模拟 COM 必须是 ADC。
 */
typedef struct {
    const char       *name;        /**< 片名（诊断用） */
    uint16_t          com_resource;/**< COM 端点 = cfg_io_resource 下标 */
    HalPort_HandleType inh;        /**< 仅 PER_CHIP 且可控时非 NULL；其余必须 NULL */
    uint16_t          settle_us;   /**< 0=继承组；非 0 表示附加下限（生效取 max） */
    uint8_t           group;       /**< 所属组下标（必须与所在区间一致） */
} cfg_io_mux_chip_t;

/**
 * @brief 一条逻辑信号（**产品**绑定；同板可换产品）
 *
 * @note  @ref initial_value 与 @ref safe_value 是**逻辑值**（有效=1 / 无效=0），
 *        物理电平由 @ref active_high 换算；模拟量例外，它们是工程量（×1000）。
 * @note  `cal_*` 只对 @ref CFG_IO_DIR_AI 有意义：`phys_milli = raw * num / den`。
 * @warning `diag_faults` 是**产品要求**，必须在 @ref cfg_io_resource_t::capability 里找得到对应位，
 *          否则 `IoHwAb_Init` 拒绝启动（要求 ⊆ 能力）。
 */
typedef struct {
    uint16_t    id;                 /**< 稳定逻辑 ID（**不取表下标**；诊断与跨表引用用它） */
    uint16_t    route;              /**< @ref cfg_io_route_t 下标 */
    const char *name;               /**< 业务名（日志/命令面显示） */
    uint8_t     dir;                /**< @ref CFG_IO_DIR_DI 等 */
    uint8_t     kind;               /**< @ref CFG_IO_KIND_BOOL / @ref CFG_IO_KIND_PHYS_MILLI */
    uint8_t     active_high;        /**< 1=物理高即逻辑真；仅数字信号 */
    uint8_t     enabled;            /**< 变体启用（0=DISABLED 质量） */
    uint16_t    period_ms;          /**< 采样/执行周期 */
    uint16_t    max_age_ms;         /**< 最大有效年龄（必须 > period_ms） */
    uint8_t     debounce_ms;        /**< 数字去抖窗口（0=不去抖） */
    uint8_t     recovery_policy;    /**< @ref CFG_IO_RECOV_NEXT_REQUEST 等 */
    uint8_t     diag_faults;        /**< 产品**要求**的诊断位（同 capability 位定义） */
    uint8_t     diag_action_short;  /**< @ref CFG_IO_DIAG_FORCE_SAFE 等 */
    uint8_t     diag_action_open;   /**< @ref CFG_IO_DIAG_KEEP 等 */
    uint8_t     reserved;           /**< 对齐保留（显式写 0） */
    uint16_t    detect_period_ms;   /**< 诊断检测周期（0=不检测） */
    uint16_t    shutdown_budget_ms; /**< 从检测到安全动作的预算（0=未定，不得声称"立即"） */
    int32_t     cal_scale_num;      /**< AI：raw→工程量 的分子（如 5000） */
    uint16_t    cal_scale_den;      /**< AI：分母（如 4095） */
    uint16_t    cal_unit;           /**< AI：@ref CFG_IO_UNIT_V 等（PHYS_MILLI 的基准单位） */
    int32_t     initial_value;      /**< 初始化值（逻辑值 / 工程量×1000） */
    int32_t     safe_value;         /**< 安全值（短路强制写；逻辑值 / 工程量×1000） */
} cfg_io_signal_t;

/* ── 表长与稳定信号 ID（**生成物**）────────────────────────────
 * ★ 这些是**配置事实**，由 cfg_tool 从 `io.yaml` + `pins.yaml` 生成到
 *   `cfg_io_ids.h`。以前手写在这里：加一个信号要同步"ID 宏 / SIGNAL_NUM /
 *   cfg_io.c 的表行"三处 —— 漏 ID 宏会编译通过但 ID 撞车，是最难查的一种。
 *   `cfg_io.c` 的 `_Static_assert` 与生成物共用同一组宏 ⇒ 漂移在编译期就报。
 *   cfgcheck 的 R32 也从这里读（已把 `cfg_io_ids.h` 加进宏来源）。 */
#include "cfg_io_ids.h"

/** @brief 单组片数上限（软件容量，与具体配置无关，故不放进生成头） */
#define CFG_IO_MUX_CHIP_MAX_PER_GROUP (4U)

/* ── 表访问器（只读；调用方不拥有）──────────────────────────── */

/** @brief 物理资源表；@param[out] num 可为 NULL */
const cfg_io_resource_t *cfg_io_resources(uint16_t *num);

/** @brief 物理路径表；@param[out] num 可为 NULL */
const cfg_io_route_t *cfg_io_routes(uint16_t *num);

/** @brief 逻辑信号表；@param[out] num 可为 NULL */
const cfg_io_signal_t *cfg_io_signals(uint16_t *num);

/** @brief RS2260 组表；空配置返回 NULL 并写 `*num = 0`；@param[out] num 可为 NULL */
const cfg_io_mux_group_t *cfg_io_mux_groups(uint16_t *num);

/** @brief RS2260 片表；空配置返回 NULL 并写 `*num = 0`；@param[out] num 可为 NULL */
const cfg_io_mux_chip_t *cfg_io_mux_chips(uint16_t *num);

/** @brief I²C 扩展器表；空配置返回 NULL 并写 `*num = 0`；@param[out] num 可为 NULL */
const cfg_io_expander_t *cfg_io_expanders(uint16_t *num);

/* ── 稳定信号 ID ──────────────────────────────────────────────
 * 定义在 `cfg_io_ids.h`（生成物，已在上面的 `#include` 引入）。
 * **ID 是接口**：RTE / 诊断 / 台架脚本按 `CFG_IO_SIG_<NAME>` 引用 ——
 * 改信号名等于改接口，必须三处同批改（io.yaml、rte.yaml、使用方）。 */

/* 注：**ID→下标的查找放在 IoHwAb**，不在 cfg 层。
 * cfg 的准入门槛是"表 + 只读访问器（返回不可变表 + 写计数）"，
 * 查找属于逻辑，放进 cfg 就会成为第二类业务函数（见 10-设计/cfg层组织与配置工具就绪.md）。 */

#ifdef __cplusplus
}
#endif

#endif /* CFG_IO_H */
