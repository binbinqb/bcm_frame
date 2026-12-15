/**
 * @file    cfg_io_ids.h
 * @brief   cfg_io 的表长与稳定信号 ID（cfg_tool 生成）
 *
 * @warning ★★ 本文件由工具生成，不要手改 ★★
 *          真源：`io.yaml` + `pins.yaml`；`cfg_io.h` 直接包含本文件。
 *
 * @note 信号 ID 是**接口**：RTE / 诊断 / 台架脚本都按 `CFG_IO_SIG_<NAME>` 引用。
 *       改名字等于改接口，必须三处同批改（本文件、rte.yaml、使用方）。
 *
 * @author  binbina
 * @date    2026-11-09
 */
#ifndef CFG_IO_IDS_H
#define CFG_IO_IDS_H

/* 表长：与 cfg_io.c 的 _Static_assert 成对，改一处不改另一处就编译失败 */
#define CFG_IO_RESOURCE_NUM   (7U)
#define CFG_IO_ROUTE_NUM      (7U)
#define CFG_IO_SIGNAL_NUM     (7U)

/* MUX / 扩展器：本版工具不生成，恒 0（工程侧有硬件时手工维护） */
#define CFG_IO_MUX_GROUP_NUM  (0U)
#define CFG_IO_MUX_CHIP_NUM   (0U)
#define CFG_IO_EXP_NUM        (0U)

/* 稳定信号 ID（= cfg_io_signal_t::id，不用表下标） */
#define CFG_IO_SIG_LOCALKEY1     (0x0100U)  /**< 按键 1（PTA12，按下为低） */
#define CFG_IO_SIG_LOCALKEY2     (0x0101U)  /**< 按键 2（PTA13） */
#define CFG_IO_SIG_LOCALKEY3     (0x0102U)  /**< 按键 3（PTA14） */
#define CFG_IO_SIG_LOCALPOTI     (0x0110U)  /**< 电位计（ADC0_SE12 / PTC14） */
#define CFG_IO_SIG_LOCALLEDR     (0x0120U)  /**< RGB 红（PTD1，0=亮） */
#define CFG_IO_SIG_LOCALLEDG     (0x0121U)  /**< RGB 绿（PTD3） */
#define CFG_IO_SIG_LOCALLEDB     (0x0122U)  /**< RGB 蓝（PTA17） */

#endif /* CFG_IO_IDS_H */
