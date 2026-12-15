/**
 * @file    hal_comm.h
 * @brief   HAL 库公共层 —— 全 HAL 唯一真源（single source of truth）
 * @author  binbina
 * @version 1.1.1
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.1.0 | 2026-10-26 | binbina | 建立修改记录。HAL_ASSERT 由空宏改为真实断言：新增 HAL_ERR_ASSERT 错误码、hal_assert_fail 落点、hal_assert_count / hal_assert_get_last 查询接口与可覆盖弱符号 hal_assert_hook，消除"钩子定义了但无消费者"缺陷 |
 * @ingroup hal_comm
 * | V1.1.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#ifndef HAL_COMM_H
#define HAL_COMM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup hal_comm HAL 公共层
 * @brief 全 HAL 共享的类型、状态码、错误处理契约、实例基类 @{
 */

/** @brief HAL 库主版本号（接口不兼容变更时 +1） */
#define HAL_VERSION_MAJOR   (2U)
/** @brief HAL 库次版本号（向后兼容新增接口时 +1） */
#define HAL_VERSION_MINOR   (0U)
/** @brief HAL 库补丁版本号 */
#define HAL_VERSION_PATCH   (0U)
/** @brief HAL 库版本字符串（人可读，如 "1.0.0"） */
#define HAL_VERSION_STR     "2.0.0"

/** @brief HAL 统一状态码（全模块唯一返回值类型） */
typedef enum {
    HAL_OK = 0,                 /**< 成功 */

    HAL_ERR_PARAM         = -1, /**< 参数非法（编程 bug，开发期应被断言捕获） */
    HAL_ERR_NOT_INIT      = -2, /**< 未初始化 */
    HAL_ERR_BUSY          = -3, /**< 资源忙 / 事务进行中 */
    HAL_ERR_TIMEOUT       = -4, /**< 超时 */
    HAL_ERR_NOT_SUPPORTED = -5, /**< 不支持的操作 */
    HAL_ERR_NOT_READY     = -6, /**< 未就绪（等外部条件，如 CAN 未启动） */
    HAL_ERR_OVERFLOW      = -7, /**< 溢出（队列/FIFO） */
    HAL_ERR_NO_DATA       = -8, /**< 无数据（正常查询结果，非错误） */
    HAL_ERR_HARDWARE      = -9, /**< 硬件故障（不可恢复） */
    HAL_ERR_ALREADY_INIT  = -10, /**< 重复初始化 */
    HAL_ERR_ASSERT        = -11, /**< 断言失败（P0 编程错误，详见 HAL_ASSERT） */

    /* I2C：-100 */
    HAL_ERR_I2C_NACK         = -100, /**< I2C 从设备 NACK */
    HAL_ERR_I2C_ARBITR       = -101, /**< I2C 总线仲裁丢失 @reserved 预留：主机单主场景不产生 */

    /* CAN：-200 */
    HAL_ERR_CAN_BUS_OFF      = -200, /**< CAN 总线关闭（致命，可自动恢复） */
    HAL_ERR_CAN_TX_FULL      = -201, /**< CAN 发送邮箱满 */
    HAL_ERR_CAN_RX_OVERFLOW  = -202, /**< CAN 接收队列溢出（丢新 + 计数） */
    HAL_ERR_CAN_CANCELLED    = -203, /**< CAN 在途请求被 stop/deinit 取消（结果未知） */

    /* DFlash：-300 */
    HAL_ERR_DFLASH_ALIGN     = -300, /**< DFlash 地址/长度未对齐 */
    HAL_ERR_DFLASH_VERIFY    = -301, /**< DFlash 回读校验失败 */
    HAL_ERR_DFLASH_ERASE     = -302, /**< DFlash 擦除失败 */

    HAL_ERR_PFLASH_ALIGN     = -310, /**< PFlash 地址/长度未对齐 */
    HAL_ERR_PFLASH_VERIFY    = -311, /**< PFlash 回读校验失败 */
    HAL_ERR_PFLASH_ERASE     = -312, /**< PFlash 擦除失败（含擦后回读不为全 0xFF） */
    HAL_ERR_PFLASH_PROGRAM   = -313, /**< PFlash 编程命令失败（≠回读不符，见 VERIFY） */

    HAL_ERR_UART_FRAME       = -400, /**< UART 帧错误 @reserved */
    HAL_ERR_UART_PARITY      = -401, /**< UART 奇偶校验错误 @reserved */
    HAL_ERR_UART_OVERRUN     = -402, /**< UART 接收溢出 @reserved */
    HAL_ERR_UART_BREAK       = -403, /**< UART LIN break 检测 @reserved */

    /* SPI：-500（@reserved：SPI 当前只上报 HAL_ERR_TIMEOUT，硬件错误位未接） */
    HAL_ERR_SPI_RX_OVERFLOW  = -500, /**< SPI 接收溢出 @reserved */
    HAL_ERR_SPI_MODE_FAULT   = -501, /**< SPI 模式错误（从机 SOUT 冲突等）@reserved */

    /* ADC：-600 */
    HAL_ERR_ADC_CH_INVALID   = -600, /**< ADC 通道号非法 */
    HAL_ERR_ADC_CONV_TIMEOUT = -601, /**< ADC 转换超时（触发链路异常） */

    /* PWM：-700 */
    HAL_ERR_PWM_FREQ_INVALID = -700, /**< PWM 频率非法 */
    HAL_ERR_PWM_DUTY_INVALID = -701, /**< PWM 占空比非法（越界/勘误区间） */

    /* CLOCK：-800 */
    HAL_ERR_CLOCK_PLL_LOCK_FAIL = -800, /**< PLL 锁相失败（致命） */
    HAL_ERR_CLOCK_SRC_INVALID   = -801, /**< 时钟源非法 */

    /* CMU：-900 */
    HAL_ERR_CMU_CLOCK_LOST   = -900, /**< 时钟失锁（致命） */

    /* WDG：-1000 */
    HAL_ERR_WDG_REFRESH_FAIL = -1000, /**< 看门狗喂狗失败（致命） */

    /* 后续模块续接（-1100 起） */
} hal_status_t;

/** @brief HAL 统一错误上下文 */
typedef struct {
    hal_status_t code;          /**< 错误码 */
    uint8_t      instance;      /**< 哪个实例（0/1/2…） */
    uint16_t     extra;         /**< 附加信息（表下标 / 阶段 / 参数） */
} hal_err_t;

/**
 * @brief 断言失败现场（最近一次）
 * @details 用于回答"哪一行断言的"——只给一个计数无法定位问题。
 */
typedef struct {
    const char *file;   /**< 触发文件（`__FILE__`；IAR 下可能含完整路径） */
    uint32_t    line;   /**< 触发文件内行号（`__LINE__`） */
} hal_assert_info_t;

/**
 * @brief 断言失败落点（P0 编程错误，由 @ref HAL_ASSERT 宏调用）
 * @param [in] file 触发文件（`__FILE__`，不得为 NULL；仅保存指针，不复制内容）
 * @param [in] line 触发文件内行号
 * @note 默认不停机。车规 ECU 不应因一条参数校验断言就停在路上； 需要"立即停机等调试器"时，由应用层覆盖 @ref hal_assert_hook。
 * @warning 本函数可在 ISR 上下文被调用 ⇒ ③ 的覆盖实现必须 ISR 安全。
 */
void hal_assert_fail(const char *file, uint32_t line);

/**
 * @brief 取断言累计次数（只增不清；0 = 从未发生）
 * @return 自复位以来的断言失败次数
 */
uint32_t hal_assert_count(void);

/**
 * @brief 取最近一次断言失败的现场
 * @param [out] out 输出缓冲，不得为 NULL
 * @retval HAL_OK 读取成功
 * @retval HAL_ERR_PARAM @p out 为 NULL
 * @note 从未断言过时，输出 `file = NULL`、`line = 0`
 */
hal_status_t hal_assert_get_last(hal_assert_info_t *out);

/**
 * @brief 断言通知钩子（弱符号，默认空实现）
 * @param [in] file 触发文件
 * @param [in] line 触发文件内行号
 * @details 应用层提供同名强符号即可接管（与 @ref hal_user_error_hook 同一套路）， 无需修改 HAL。典型实现：调试轨打印后停机，量产轨记 DTC 后恢复。
 * @warning 可能被 ISR 调用（断言落点不区分上下文） ⇒ 实现必须 ISR 安全：只置标志 / 计数 / 入队， 不得阻塞、不得打印、不得动态分配。
 */
void hal_assert_hook(const char *file, uint32_t line);

/**
 * @brief 断言宏（P0 编程错误落点）
 * @param cond 断言条件，必须是本质布尔表达式 （指针判空请写 `p != NULL`，不要直接传指针 —— MISRA C:2012 Rule 14.4）
 */
#ifndef HAL_ASSERT
#define HAL_ASSERT(cond)                                                \
    do {                                                                \
        if (!(cond)) {                                                  \
            hal_assert_fail(__FILE__, (uint32_t)__LINE__);              \
        }                                                               \
    } while (0)
#endif

/** @brief HAL 库版本信息 */
typedef struct {
    uint8_t     major;      /**< 主版本（接口不兼容变更时 +1） */
    uint8_t     minor;      /**< 次版本（向后兼容新增时 +1）   */
    uint8_t     patch;
    const char *str;        /**< 版本字符串，如 "1.0.0"        */
} hal_version_t;

/**
 * @brief 取 HAL 库版本信息
 * @param [out] out 输出缓冲
 * @retval HAL_OK 读取成功
 * @retval HAL_ERR_PARAM @p out 为 NULL
 */
hal_status_t hal_get_version(hal_version_t *out);

/**
 * @brief 致命错误分发（P2 落点）—— HAL 内部统一入口
 * @param [in] status 错误码 @ref hal_status_t（与 @p err.code 同源）
 * @param [in] err 错误上下文（按值传递，无生命周期问题）
 */
void hal_error_dispatch(hal_status_t status, hal_err_t err);

/**
 * @brief 应用层致命错误处理钩子（弱符号，默认空实现）
 * @param [in] status 错误码 @ref hal_status_t
 * @param [in] err 错误上下文（按值传递）
 * @details 应用层提供同名强符号即可接管，无需修改 HAL。 车规 BCM 建议实现为"进安全态 / 记 DTC"。
 */
void hal_user_error_hook(hal_status_t status, hal_err_t err);

/** @brief 取致命错误累计次数（P2 级，只增不清；0 = 从未发生） */
uint32_t hal_error_count(void);

/**
 * @brief 取最近一次致命错误的上下文
 * @param [out] out 输出缓冲
 * @retval HAL_OK 读取成功
 * @retval HAL_ERR_PARAM @p out 为 NULL
 */
hal_status_t hal_error_get_last(hal_err_t *out);

/** @brief 致命错误落点宏（模块内部调用） */
#ifndef HAL_ERROR_HANDLER
#define HAL_ERROR_HANDLER(status, err)  hal_error_dispatch((status), (err))
#endif

/**
 * @brief HAL 对象基类
 * @details 所有对象结构体（@ref hal_i2c_t 等）的第一个成员必须是它， 框架层据此用 `(hal_obj_t *)obj` 统一遍历/诊断/复位所有实例。
 * @note 首两字段顺序冻结：对象结构体固定为 `{ hal_obj_t obj; const hal_xxx_ops_t *ops; 私有字段… }`。
 */
typedef struct {
    const char *name;           /**< 实例名（调试/日志用） */
    uint8_t     instance;       /**< 硬件实例号 */
} hal_obj_t;

/** @brief 数组元素个数 */
#define HAL_ARRAY_SIZE(a)       (sizeof(a) / sizeof((a)[0]))
/** @brief 显式标记未使用变量，抑制告警 */
#define HAL_UNUSED(x)           ((void)(x))
/** @brief 取较小值 */
#define HAL_MIN(a, b)           ((a) < (b) ? (a) : (b))
/** @brief 取较大值 */
#define HAL_MAX(a, b)           ((a) > (b) ? (a) : (b))

/**
 * @}
 */ /* end of defgroup hal_comm */

#ifdef __cplusplus
}
#endif

#endif /* HAL_COMM_H */
