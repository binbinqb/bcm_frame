/**
 * @file    sig.h
 * @brief   Signal Binding（T12）：帧级适配——初值、新鲜度、定点换算、枚举
 *
 * @details 本模块只回答一件事：**"这一帧信号现在能不能用、值是多少"**。
 *          位布局（起始位/位宽/端序）**不在这里**——它只由 cantools codec 生成物描述；
 *          本层通过生成的 `sig_ext.c` 适配器调用 codec 的 pack/unpack。
 *
 * | 做 | 不做 |
 * |---|---|
 * | 帧级读取：首帧前用矩阵初值、超时标 STALE 但保留旧值 | 不做位切片/位打包（codec 独占） |
 * | 新鲜度三态 `FRESH/STALE/NEVER`（不是 AUTOSAR 四态） | 不判断故障（`Fault(0x2)` 由业务写） |
 * | 原始值 → 工程量（×1000 定点）与枚举名 | 不替换 `Invalid`/`Fault` 值，不写替代值 |
 * | TX 整帧写入 + 事件 PDU 的显式发送请求 | 不做发送节奏（Com 的周期/最小间隔） |
 * | 语义表访问（命令面/测试） | 不持有 CAN ID / 网络 / 引脚 |
 *
 * @section SIG_QUALITY 三态的含义（都来自项目资料，不是 AUTOSAR 默认）
 * - `SIG_FRESH`：收到过且在 Com 超时门限内。**只表示"新鲜"，不表示"值可用"**——
 *   对端明确发来的 `Invalid(0x3)`、`Fault(0x2)` 同样是 FRESH，业务自己解释枚举；
 * - `SIG_STALE`：收到过但已超时。**值仍返回超时前那一帧**（功能规范 p65：
 *   报文丢失"保持丢失之前的状态"），不清零、不写替代值；
 * - `SIG_NEVER`：从未收到过（**含首次超时之后**）。返回矩阵初值。
 *
 * @section SIG_WHY_FIRST_TIMEOUT 为什么必须区分"首次超时"与"有旧值的超时"
 * Com 的 `state` 在两种情况都是 `COM_RX_TIMEOUT`；若只看它，
 * "上电后一帧都没收到就超时"会被映射成 STALE——而这时根本没有旧值可返回。
 * 所以本模块用 `com_rx_snapshot_t::ever_received` 判定 NEVER，
 * 不用 `last_ms == 0`（零时刻也可能真收到帧）。
 *
 * @section SIG_TX_CONTRACT TX 合同
 * - `Sig_TxWrite`：整帧 pack 进影子 + `Com_UpdateTx`，**不触发发送**；
 * - `Sig_TxRequest`：仅**事件型** PDU 可用（周期型返回 `HAL_ERR_PARAM`，
 *   由 Com 的节拍发）；业务不需要知道 `tx_idx`；
 * - **首发默认等业务第一次写**：`Sig_Init` 不把初值帧推上总线，
 *   避免对端把"还没准备好"当成真实状态；需要首发的报文逐项显式打开（后续配置项）；
 * - "请求受理" ≠ "已上总线"：后者看 Com 的 `tx_confirmed` / `tx_bus_failed`。
 *
 * @section SIG_OWNER 所有权
 * - 接收历史（是否收到过、序号、观测时刻）= **Com**；
 * - 新鲜度、初值、定点、枚举 = **Binding**；
 * - TX 影子 = **Binding**；发送节奏 = **Com**；
 * - 业务快照/输入副本 = **RTE（T13）**。
 *
 * @warning 单上下文所有者：`Sig_Init`/`Sig_TxWrite`/`Sig_TxRequest` 与 Com 的调用者
 *          同上下文（裸机主循环或**一个** RTOS 任务）。`Sig_RxRead` 只读 Com 快照，
 *          但 Com 快照本身也由同一所有者维护，不承诺跨任务无锁。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-29 | binbina | 新增 `Sig_PhysToRaw`（T13 端口层反算入口，精确可逆、否则拒绝） |
 * | V1.0.0 | 2026-10-29 | binbina | 首版（T12 V2.0 设计）：三态质量、类型化帧适配、初值对象、TX 事件请求；位布局只由 codec 描述 |
 *
 * @ingroup bsw_sig
 */
#ifndef SIG_H
#define SIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hal_comm.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 绑定方向 */
typedef enum {
    SIG_DIR_RX = 0,   /**< 接收：从 Com 快照解包 */
    SIG_DIR_TX = 1    /**< 发送：打包进 Com 待发载荷 */
} sig_dir_t;

/** @brief 信号新鲜度（**不是值语义**，见文件头 SIG_QUALITY） */
typedef enum {
    SIG_FRESH = 0,   /**< 收到过且在超时门限内 */
    SIG_STALE = 1,   /**< 已超时：值仍是超时前那一帧（C3） */
    SIG_NEVER = 2    /**< 从未收到：值来自矩阵初值（C4） */
} sig_quality_t;

/** @brief 一个枚举项（raw 值 + 名称） */
typedef struct {
    int32_t     raw;   /**< 总线原始值 */
    const char *name;  /**< DBC/矩阵里的文本（只给命令面，业务应比较 raw） */
} cfg_sig_choice_t;

/** @brief 一个报文布局（= 一份 codec 生成物） */
typedef struct {
    const char *name;         /**< 报文名（DBC 原文） */
    int  (*unpack)(void *dst, const uint8_t *data, size_t len);   /**< codec 解包适配器 */
    int  (*pack)(uint8_t *data, size_t len, const void *src);     /**< codec 打包适配器 */
    void (*init)(void *dst);  /**< codec 的 memset(0)，**不含矩阵初值** */
    bool (*validate)(const void *frame); /**< 字段范围/枚举校验（通用 TX 入口也走它） */
    const void *initial;      /**< 类型化初值对象（矩阵初值，台架可全 0） */
    uint16_t    struct_size;  /**< 结构体字节数（RTE 快照按此拷贝） */
    uint16_t    first_sig;    /**< 语义表首下标 */
    uint16_t    sig_num;      /**< 本布局信号数 */
    uint8_t     frame_len;    /**< codec 认为的帧长（必须等于 Com 的 DLC） */
} sig_layout_t;

/** @brief 一个绑定实例（布局 + 方向 + I-PDU）。同布局可多实例，状态互不共享 */
typedef struct {
    const char *name;  /**< 绑定名（生成物唯一；同布局同方向多实例靠它区分） */
    uint8_t  layout;   /**< 布局下标 */
    uint8_t  dir;      /**< @ref sig_dir_t */
    uint16_t pdu;      /**< 上层 I-PDU 号（与 Com/PduR 同一编号空间） */
} sig_binding_t;

/** @brief 一个信号的语义（**无位字段**：位布局归 codec） */
typedef struct {
    const char             *name;         /**< 信号名（DBC 原文） */
    int32_t                 initial;      /**< 矩阵初值（bit0 为 1 才有效） */
    int32_t                 invalid;      /**< 矩阵 Invalid 值（bit1 为 1 才有效） */
    int32_t                 scale_num;    /**< factor 的精确分子 */
    int32_t                 scale_den;    /**< factor 的精确分母（>0） */
    int32_t                 offset_milli; /**< offset × 1000 */
    const cfg_sig_choice_t *choices;      /**< 枚举表；NULL = 无 */
    uint8_t                 choice_num;   /**< 枚举项数 */
    uint8_t                 flags;        /**< bit0 有初值 / bit1 有 Invalid */
} sig_semantic_t;

/** @brief 一次读取的元信息（RTE 快照用） */
typedef struct {
    sig_quality_t quality;   /**< 新鲜度 */
    uint32_t      rx_at_ms;  /**< ISR 观测时刻（Com 透传；从未收到为 0） */
    uint32_t      seq;       /**< 接收序号：同一 seq = 同一版载荷 */
} sig_info_t;

/**
 * @brief 初始化：解析绑定到 Com 表下标、装载 TX 影子初值
 *
 * @return HAL_OK；绑定指向的 PDU 在 Com 表里找不到（配置漂移）、
 *         或同一 (方向, PDU) 重复绑定、或表为空时返回 HAL_ERR_PARAM
 * @pre   必须在 @ref Com_Init 之后调用（要按 PDU 查 Com 的 RX/TX 表下标）
 * @note  幂等性与 Com 一致：重复调用会复位 TX 影子与绑定解析结果，
 *        不重置 Com 自己的接收历史。
 * @note  **不把初值帧推上总线**：TX 首发等业务第一次 @ref Sig_TxWrite。
 */
hal_status_t Sig_Init(void);

/**
 * @brief 读一帧（RX 绑定）：首帧前用初值，超时保留旧值
 * @param[in]  binding 绑定下标（生成物 `CFG_SIG_BIND_*`；业务应使用 `sig_ext.h` 的类型化包装）
 * @param[out] out     解包后的整帧（布局结构体；非 NULL）
 * @param[out] info    质量/观测时刻/序号；可为 NULL
 * @return HAL_OK / HAL_ERR_PARAM（绑定非法/方向不是 RX/out 为 NULL/解包长度不符）
 *         / HAL_ERR_NOT_INIT
 * @note   质量映射：`ever_received=0` → NEVER（即使 Com 已首次超时）；
 *         `OK` → FRESH；`TIMEOUT` → STALE（载荷是超时前最后一帧）。
 * @note   同一 `info->seq` 的两次读取必然对应同一版载荷；跨 seq 可能不同版。
 */
hal_status_t Sig_RxRead(uint8_t binding, void *out, sig_info_t *info);

/**
 * @brief 写一整帧（TX 绑定）：pack → 影子 → `Com_UpdateTx`，**不触发发送**
 * @param[in] binding 绑定下标
 * @param[in] in      整帧结构体（非 NULL）
 * @return HAL_OK / HAL_ERR_PARAM（绑定非法/方向不是 TX/in 为 NULL/pack 失败）
 *         / HAL_ERR_NOT_INIT
 * @note   **通用入口同样校验**（T12 评审 P0-2 修复后）：先过 `layout.validate`
 *         （原始范围 + 枚举白名单），再 pack、再 `Com_UpdateTx`，最后才写影子。
 *         任何一步失败都不改影子、不改已提交载荷；pack 的成功判据是
 *         **返回值等于帧长**（cantools 成功返回写入字节数）。
 * @note   业务层不要直接调用本函数：整帧接口会绕过 T13 的写意图仲裁（多写者丢更新）。
 */
hal_status_t Sig_TxWrite(uint8_t binding, const void *in);

/**
 * @brief 读 TX 影子（命令面 read-modify-write 用；业务不应依赖）
 * @param[in]  binding 绑定下标（TX）
 * @param[out] out     影子整帧（非 NULL）
 * @return HAL_OK / HAL_ERR_PARAM / HAL_ERR_NOT_INIT
 * @note   从未写过时返回初值对象（与 RX 的 NEVER 语义对齐）。
 */
hal_status_t Sig_TxStaged(uint8_t binding, void *out);

/**
 * @brief 请求发送一个**事件型** TX 绑定
 * @param[in] binding 绑定下标（TX）
 * @return HAL_OK（已受理）/ HAL_ERR_PARAM（方向不是 TX / 该 PDU 是周期型 /
 *         绑定非法 / 最小间隔未到 / 组关闭）/ HAL_ERR_NOT_INIT
 * @note   周期型 PDU **不支持**提前触发：由 Com 按节拍发送。
 * @note   受理 ≠ 上总线：成功与否看 Com 的确认计数。
 */
hal_status_t Sig_TxRequest(uint8_t binding);

/**
 * @brief 原始值 → 工程量（×1000 定点）
 * @param[in]  sig_index 语义表下标（生成物 `CFG_SIG_*`）
 * @param[in]  raw       总线原始值
 * @param[out] phys_milli 工程量 ×1000（如 12.5 km/h → 12500）
 * @return HAL_OK / HAL_ERR_PARAM（下标越界/参数空/中间值溢出 int32）/ HAL_ERR_NOT_INIT
 * @note   换算：`phys_milli = raw * scale_num * 1000 / scale_den + offset_milli`，
 *         整数除法**向零截断**（不四舍五入）；中间值用 int64 计算并检查回写范围。
 */
hal_status_t Sig_PhysMilli(uint16_t sig_index, int32_t raw, int32_t *phys_milli);

/**
 * @brief 原始值 → 枚举名（只给命令面/日志；业务应比较 raw）
 * @param[in]  sig_index 语义表下标
 * @param[in]  raw       总线原始值
 * @param[out] name      枚举名（非 NULL）；该信号无枚举或值不在表内时返回错误
 * @return HAL_OK / HAL_ERR_PARAM（无枚举/值不在表内/参数空）/ HAL_ERR_NOT_INIT
 */
hal_status_t Sig_EnumName(uint16_t sig_index, int32_t raw, const char **name);

/**
 * @brief 取信号所属布局（命令面用）
 * @param[in]  sig_index 语义表下标
 * @param[out] layout    布局下标
 * @param[out] rel_idx   在布局内的序号（0..sig_num-1；供字段访问表用）
 * @return HAL_OK / HAL_ERR_PARAM / HAL_ERR_NOT_INIT
 */
hal_status_t Sig_LayoutOf(uint16_t sig_index, uint8_t *layout, uint16_t *rel_idx);

/**
 * @brief 找某个布局在指定方向上的绑定下标（命令面用）
 * @param[in]  layout 布局下标
 * @param[in]  dir    @ref sig_dir_t
 * @param[out] binding 绑定下标
 * @return HAL_OK / HAL_ERR_PARAM（该布局没有这个方向）/ HAL_ERR_NOT_INIT
 */
hal_status_t Sig_BindingOf(uint8_t layout, sig_dir_t dir, uint8_t *binding);

/**
 * @brief 语义表项（命令面/测试）
 * @param[in]  sig_index 语义表下标
 * @param[out] out       表项指针（指向 const 表，调用方不拥有）
 * @return HAL_OK / HAL_ERR_PARAM / HAL_ERR_NOT_INIT
 */
/**
 * @brief 工程量（×1000）→ 总线原始值（**精确反算**，T13 端口层的唯一入口）
 * @param[in]  sig_index  语义表下标（生成物 `CFG_SIG_*`）
 * @param[in]  phys_milli 工程量 ×1000（如 12.5 → 12500）
 * @param[out] raw        反算结果（非 NULL）
 * @return HAL_OK / HAL_ERR_PARAM（下标越界/raw 为空/无法精确表示/中间值溢出）
 * @retval HAL_ERR_PARAM 当 `(phys_milli − offset_milli)` 不能被 `scale×1000` 整除
 * @note   **默认精确**：不做四舍五入、不截断。需要量化的端口必须在其生成配置里
 *         显式选择舍入策略，并由端口层自己做（本函数永远不替调用方猜）。
 * @note   与 @ref Sig_PhysMilli 互为逆运算；两者是**全工程唯一**的定点换算实现。
 * @warning 本函数只做换算与容量检查，**不做**位宽/枚举范围检查 —— 后者由
 *          `layout.validate` 在整帧提交时统一判（避免两处判据不一致）。
 */
hal_status_t Sig_PhysToRaw(uint16_t sig_index, int32_t phys_milli, int32_t *raw);

hal_status_t Sig_Semantic(uint16_t sig_index, const sig_semantic_t **out);

#ifdef __cplusplus
}
#endif

#endif /* SIG_H */
