/**
 * @file    hal_wdg.h
 * @brief   看门狗管理 HAL — 通用接口（平台无关）
 * @author  binbina
 * @version 1.0.1
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#ifndef HAL_WDG_H
#define HAL_WDG_H

#include "hal_comm.h"
#include "hal_fwd.h"

/** @brief 看门狗类型 */
typedef enum {
    HAL_WDG_TYPE_INTERNAL,   /**< MCU 内置 WDG 外设 */
    HAL_WDG_TYPE_GPIO,       /**< 外部电平看门狗(GPIO 翻转) */
    HAL_WDG_TYPE_SPI,        /**< SBC SPI 命令帧喂狗 */
} hal_wdg_type_t;

/** @brief 看门狗配置项（一行描述一路看门狗, 纯数据表） */
typedef struct hal_wdg_cfg {
    hal_wdg_type_t   type;        /**< 看门狗类型 */
    const char      *name;        /**< 名称(调试/日志用) */
    uint32_t         feed_ms;     /**< 喂狗周期(ms) */
    bool             enabled;     /**< 是否使能(false=初始化但不启动) */

    uint32_t         timeout_ms;  /**< 超时时间(ms), 0=用默认 */
    bool             window_en;   /**< 窗口模式(量产必开) */

    const HalPort_PinType *gpio_pin;    /**< 喂狗脚句柄(HalDio_HandleType) */

    const void      *spi_bus;     /**< SPI 通道句柄（板级事实） */
} hal_wdg_cfg_t;

/**
 * @brief 初始化所有已配置的看门狗
 * @retval HAL_OK 全部 cfg 表项初始化完成
 * @retval HAL_ERR_HARDWARE 内置 WDG 配置回读校验失败（TOVAL/预分频未写入， 可用 @ref hal_wdg_is_cfg_ok 定位是哪一路）
 * @note 失败不停车：外部 GPIO 看门狗仍然生效，呼叫方只需记录/上报。
 */
hal_status_t hal_wdg_init(void);

/**
 * @brief 启动所有已配置的看门狗
 * @details 内部 WDG 走 @c WdgDrv_Enable ; GPIO/SPI 无显式启动动作(外部芯片上电即运行)。 只启动 @c cfg.enabled == true 的路。
 * @retval HAL_OK 全部待启动路均已启用
 * @retval HAL_ERR_NOT_INIT 尚未 @ref hal_wdg_init
 * @note 外部看门狗（GPIO/SPI）上电即运行，无需显式启动，恒计为成功。
 */
hal_status_t hal_wdg_enable(void);

/**
 * @brief 一步启动看门狗(init + enable)
 * @return 见 @ref hal_wdg_init 与 @ref hal_wdg_enable；init 失败优先返回。
 */
hal_status_t hal_wdg_start(void);

/** @brief 喂狗任务(放主循环) */
void hal_wdg_task(void);

/**
 * @brief 手动喂某一路
 * @param [in] idx 看门狗在 cfg 表中的下标
 * @retval HAL_OK 喂狗成功（外部 GPIO 路恒成功）
 * @retval HAL_ERR_NOT_INIT 尚未 @ref hal_wdg_init
 * @retval HAL_ERR_PARAM 下标越界
 * @retval HAL_ERR_NOT_READY 该路未启动（cfg.enabled=false）⇒ 喂了也不参与保护
 * @retval HAL_ERR_NOT_SUPPORTED 该路类型尚未实现（SPI/SBC 预留桩）
 * @retval HAL_ERR_WDG_REFRESH_FAIL 内置 WDG 配置回读未通过 ⇒ 喂狗无效， 设备将在超时后复位（同时已触发 @ref HAL_ERROR_HANDLER）
 * @note 调试用, 正常流程走 @ref hal_wdg_task（该函数不返状态，失败内部上报）。
 */
hal_status_t hal_wdg_feed(uint8_t idx);

/**
 * @brief 运行时启用某一路看门狗（覆盖 cfg 表的 @c enabled=false）
 * @param [in] idx 看门狗在 cfg 表中的下标
 * @retval HAL_OK 该路已启用（重复调用幂等）
 * @retval HAL_ERR_NOT_INIT 尚未 @ref hal_wdg_init
 * @retval HAL_ERR_PARAM 下标越界
 * @retval HAL_ERR_NOT_SUPPORTED 该路非 INTERNAL —— 外部 WDG（GPIO/SPI） 上电即运行，没有"武装"这个动作
 * @retval HAL_ERR_HARDWARE 内部 WDG 配置回读未通过（TOVAL/预分频未写入） ⇒ 此时未启用，不会留下"以为有狗其实没有"的状态
 * @note 复位后自然回到 cfg 表的默认值（未武装）⇒ 判据可重复执行，不会循环复位。
 */
hal_status_t hal_wdg_arm(uint8_t idx);

/**
 * @brief 台架诊断：暂停 / 恢复 @ref hal_wdg_task 对某一路的喂狗
 * @param [in] idx 看门狗在 cfg 表中的下标
 * @param [in] hold true=暂停喂狗，false=恢复喂狗
 * @retval HAL_OK 成功
 * @retval HAL_ERR_NOT_INIT 尚未 @ref hal_wdg_init
 * @retval HAL_ERR_PARAM 下标越界
 */
hal_status_t hal_wdg_hold(uint8_t idx, bool hold);

/** @brief 单路看门狗运行时诊断 */
typedef struct {
    uint32_t feed_count;    /**< 累计喂狗**成功**次数       */
    uint32_t feed_try;      /**< 累计喂狗**尝试**次数（含失败）—— 与 feed_count 的差即失败数 */
    uint32_t refresh_fail;  /**< 累计喂狗失败次数           */
    uint32_t last_feed_ms;  /**< 最近一次喂狗时间戳(ms)     */
    bool     enabled;       /**< 该路是否已启动              */
    bool     cfg_ok;        /**< 内置 WDG 配置回读是否通过（外部路恒 true） */
    bool     held;
} hal_wdg_diag_t;

/**
 * @brief 查询某一路运行时诊断
 * @param [in] idx 看门狗在 cfg 表中的下标
 * @param [out] out 诊断输出（不可为 NULL）
 * @retval HAL_OK 读取成功
 * @retval HAL_ERR_PARAM idx 越界或 @p out 为 NULL
 */
hal_status_t hal_wdg_get_diag(uint8_t idx, hal_wdg_diag_t *out);

/**
 * @brief 获取配置的路数
 * @return cfg_wdg 表项数
 */
uint8_t hal_wdg_count(void);

/**
 * @brief 获取某一路的配置指针
 * @param [in] idx 看门狗在 cfg 表中的下标
 * @return 配置项指针; 下标越界返回 NULL
 */
const hal_wdg_cfg_t *hal_wdg_get_cfg(uint8_t idx);

/**
 * @brief 回读某一路内部 WDG 的实际 TOVAL(诊断用)
 * @param [in] idx 看门狗在 cfg 表中的下标
 * @return TOVAL 寄存器实际值; 下标越界或非内部 WDG 返回 0
 * @note 用途: 证伪 16 位截断 —— 期望 1000ms 超时应回读 500 ticks, 若回读 62464(0xF400) 说明 128000 被硬件截断成了 488ms。
 */
uint32_t hal_wdg_get_toval(uint8_t idx);

/**
 * @brief 查询某一路内部 WDG 的配置是否真的写进去了(回读校验结果)
 * @param [in] idx 看门狗在 cfg 表中的下标
 * @retval true 回读的 TOVAL 与预分频位均符合预期
 * @retval false 不符(含下标越界/非内部 WDG)
 */
bool hal_wdg_is_cfg_ok(uint8_t idx);

#endif /* HAL_WDG_H */
