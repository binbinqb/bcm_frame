/**
 * @file    boot_main.c
 * @brief   Bootloader 主流程：请求字 → 启动决策 → 跳转 / 驻留。
 *
 * @details 启动序（与定案 §3 一致）：
 * @code
 *   ① hal_reset_init（最早）：锁存复位原因；**必须早于 board_init**，
 *      后者经 Hal_EarlyInit 会清 sticky 标志
 *   ② boot_req_take(cause == SYS)：软件复位才读请求字，其余一律只写 0
 *   ③ 快路径最小装配：时钟 + DFlash（**不碰 CAN/UART/SysTick**）
 *   ④ boot_meta_load + 两槽 boot_image_check → boot_select_run
 *   ⑤ 请求驻留 / 无镜像 / 决策失败 ⇒ 完整装配后进诊断驻留
 *      否则 ⇒ boot_jump（裸跳转，不返回）
 * @endcode
 *
 * @section BOOT_MAIN_FASTPATH 为什么快路径必须是"最小装配"
 * 裸跳转交接时，**凡是 Boot 打开过的中断源/外设都会变成 App 的隐患**：
 * SysTick 会在 App 设好时基前继续计数、CAN 会在 App 重配前继续收帧、
 * UART 会保留半截发送状态。所以快路径只碰 DFlash（读 Meta），其余
 * 全部交给 App 的 startup 重新做。
 *
 * @section BOOT_MAIN_RESIDENT 驻留为什么可以整包复用 board_init
 * 驻留是"全功能最小镜像"：CAN + CanTp + UDS 都是 App 的同一份实现，
 * 装配表按 `CONFIG_*` 自动裁剪（evk_boot 不编业务、不编 NvM/Com/Rte）。
 * 驻留路径**不允许逃逸**：Boot 已开过外设，无法裸跳回 App——退出驻留
 * 的唯一方式是诊断仪 `11 01`（软件复位），复位后请求字已清、镜像有效，
 * 自然走快路径起 App。
 *
 * @warning 本文件在 `CONFIG_BOOTLOADER=y` 的工程里参与编译；App 工程不编
 *          （源清单由 `scripts/halmodel.py` 按 BOOTLOADER 门控）。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2a 首版：请求字 + 启动决策 + 裸跳转 + 驻留循环|
 *
 * @author  binbina
 * @version 1.0.0
 */

#include "boot_main.h"

/* ★ 必须显式引入：本文件大量用 `#if defined(CONFIG_CAN/CANIF/CANTP/UDS_REF/WDG)`
 *   决定驻留循环调哪些泵。漏掉这个 include 时所有条件恒假 ⇒ 循环体被整段编译掉，
 *   表现为"循环计数飞涨、但 CAN 毫无反应"，编译/链接全绿（实测：33M 次/秒空转）。 */
#include "autoconf.h"

#include "boot_image.h"
#include "boot_jump.h"
#include "boot_layout.h"
#include "boot_meta.h"
#include "boot_req.h"
#include "boot_select.h"
#include "boot_state.h"

#include "board.h"
#include "drivers/cpu/cva/CVM014x.h"   /* CMSIS: __disable_irq / __WFI */
#include "hal_clock.h"
#include "hal_dflash.h"
#include "hal_flash.h"
#include "hal_reset.h"

#if defined(CONFIG_WDG)
#include "hal_wdg.h"
#endif
#if defined(CONFIG_CAN)
#include "hal_can.h"
#endif
#if defined(CONFIG_CANIF)
#include "canif.h"
#endif
#if defined(CONFIG_CANTP)
#include "cantp_port_bcm.h"
#endif
#if defined(CONFIG_UDS_REF)
#include "uds_ref_bcm.h"
#endif

/* ================================================================
 * 1 Meta 的 DFlash 接缝（boot_meta_io_t 的板端实现）
 * ================================================================ */

/** @brief 读：DFlash 内存映射直读。 */
static bool meta_io_read(uint32_t addr, void *dst, uint32_t len)
{
    return hal_dflash_read(addr, (uint8_t *)dst, len) == HAL_OK;
}

/** @brief 擦：DFlash 整扇区（1 KiB）。 */
static bool meta_io_erase(uint32_t addr)
{
    return hal_dflash_erase(addr) == HAL_OK;
}

/** @brief 编程：56 B 记录（phrase 对齐由 boot_meta 保证）。 */
static bool meta_io_program(uint32_t addr, const uint8_t *src, uint32_t len)
{
    return hal_dflash_program(addr, src, len) == HAL_OK;
}

/** @brief Meta 双副本地址由 `nvm_layout.h` 推导（`boot_layout.h` 已交叉校验）。 */
/** @brief 启动链路面包屑（J-Link 可读；0 = 未开始）。诊断用，不参与逻辑。 */
volatile uint32_t g_boot_trace = 0U;
/** @brief 驻留循环计数（判断"循环真的在跑"还是停在某处）。 */
volatile uint32_t g_boot_loops = 0U;

static const boot_meta_io_t s_meta_io = {
    .read = meta_io_read,
    .erase = meta_io_erase,
    .program = meta_io_program,
    .copy_addr = { BOOTIF_PARAM_A_ADDR, BOOTIF_PARAM_B_ADDR }
};

/* ================================================================
 * 2 内部工具
 * ================================================================ */

/** @brief 槽基址（下标 0 = APP_A，1 = APP_B）。 */
static uint32_t slot_base(uint8_t slot)
{
    return (slot == 0U) ? BOOTIF_APP_A_BASE : BOOTIF_APP_B_BASE;
}

/** @brief 停机等待外部复位（Bootloader 的终态；关中断 + WFI，不忙等）。 */
static void boot_idle_forever(void)
{
    __disable_irq();
    for (;;)
    {
        __WFI();
    }
}

/**
 * @brief 诊断驻留（**永不返回**）
 * @details 完整装配（`board_init`）后按 `board_task` 的同款顺序推进三个泵：
 *          CAN 轮询 → CanTp → UDS。预算与 App 一致（见 board_task 表）。
 * @note    装配失败 ⇒ 停机：没有 CAN 就没有救援通道，继续跑毫无意义。
 */
static void boot_resident(void)
{
    g_boot_trace = 91U;                /* 91: 驻留装配开始 */
    if (board_init() != HAL_OK)
    {
        g_boot_trace = 92U;            /* 92: 装配失败 */
        boot_idle_forever();
    }
    /* ★ PFlash 初始化不在 HAL 生命周期里（App 不写 PFlash，只有 Boot 需要）。
     *   漏掉它的表现是"0x31 FF00 / 0x36 一律回失败"，而编译链接全绿。 */
    if (hal_flash_init() != HAL_OK)
    {
        g_boot_trace = 94U;            /* 94: PFlash 初始化失败 */
        boot_idle_forever();
    }

    g_boot_trace = 93U;                /* 93: 驻留循环运行 */

    for (;;)
    {
        g_boot_loops++;
#if defined(CONFIG_CAN)
        hal_can_poll_all();
#endif
#if defined(CONFIG_CANIF)
        CanIf_MainFunction();
#endif
#if defined(CONFIG_CANTP)
        CantpBcm_MainFunction();
#endif
#if defined(CONFIG_UDS_REF)
        UdsRefBcm_MainFunction();
#endif
#if defined(CONFIG_WDG)
        hal_wdg_task();
#endif
    }
}

/* ================================================================
 * 3 入口
 * ================================================================ */

int Boot_Main(void)
{
    boot_req_kind_t req;
    boot_meta_t meta;
    boot_slot_view_t view[2];
    bool meta_valid = false;
    bool sys_reset;
    bool fast_path;
    uint8_t chosen = 0U;

    /* 面包屑先清零：Boot 工程的 .data 初始化依赖启动代码的 manual init，
     * 复位后 RAM 里可能残留上一轮的值（实测把 93 当成"到过驻留"的假象）。 */
    g_boot_trace = 0U;

    /* ① 复位原因必须最先锁存：board_init → Hal_EarlyInit 会清 sticky 标志。 */
    if (hal_reset_init() != HAL_OK)
    {
        boot_idle_forever();           /* 原因不可信 ⇒ 请求字也不能信 */
    }
    g_boot_trace = 1U;                 /* 1: reset_init 通过 */
    sys_reset = (hal_reset_get_cause() == HAL_RESET_CAUSE_SYS);

    /* ② 请求字：软件复位才读；其余复位只写 0 建立 ECC。 */
    req = boot_req_take(sys_reset);
    g_boot_trace = 2U + (uint32_t)req; /* 2/3: 请求字取走（3 = 有编程请求） */

    /* ③ 快路径最小装配：只碰时钟与 DFlash。 */
    fast_path = (hal_clock_init() == HAL_OK) &&
                (hal_clock_cfg_apply() == HAL_OK) &&
                (hal_dflash_init() == HAL_OK);

    g_boot_trace = fast_path ? 10U : 11U;   /* 10: 快路径装配成功 */
    if (fast_path)
    {
        boot_image_info_t tmp;
        uint8_t i;

        meta_valid = boot_meta_load(&meta, &s_meta_io);
        g_boot_trace = 20U + (meta_valid ? 1U : 0U);

        if (!meta_valid)
        {
            /* 双副本都无效（首次上电 / 产线首刷 / 记录损坏）：
             * 按定案 §4.2 的出厂默认构造**内存视图**——A=CONFIRMED、B=EMPTY、
             * preferred=A，但不落盘。没有这条，产线首刷进 A 槽的镜像永远无法运行
             * （boot_select 见 Meta 无效就 STAY），只能靠刷写通道二次启动。
             * 安全性不降低：能不能跑仍由 boot_image_check（头 + 全量 CRC）决定。 */
            uint32_t k;

            for (k = 0U; k < sizeof(meta); k++)
            {
                ((uint8_t *)&meta)[k] = 0U;
            }
            meta.slot[0].state = (uint8_t)BOOT_META_STATE_CONFIRMED;
            meta.slot[1].state = (uint8_t)BOOT_META_STATE_EMPTY;
            meta.preferred = 0U;
            meta_valid = true;
            g_boot_trace = 22U;        /* 22: 走出厂默认视图（Meta 无效） */
        }

        /* 驻留侧（0x34/36/37、31 FF03）要用同一份 Meta 快照与接缝：
         * 活动槽决定"下载写到哪个槽"，提交 PENDING 也写这份快照。 */
        BootState_Init(&meta, meta_valid, &s_meta_io);

        for (i = 0U; i < 2U; i++)
        {
            uint32_t floor_ver = meta_valid ? meta.min_security_counter : 0U;
            bool ok;

            ok = boot_image_check(slot_base(i), floor_ver, &tmp);
            view[i].hdr_valid = tmp.hdr_valid;
            view[i].img_crc_valid = tmp.crc_valid && ok;
        }

        g_boot_trace = 30U + (uint32_t)chosen;   /* 30: 即将决策 */
        if (req != BOOT_REQ_PROGRAMMING)
        {
            if (boot_select_run(&meta, meta_valid, view, &s_meta_io, &chosen) ==
                BOOT_SELECT_RUN)
            {
                g_boot_trace = 40U + (uint32_t)chosen;   /* 40/41: 决策 RUN */
                if (boot_jump_vectors_ok(slot_base(chosen)))
                {
                    boot_jump(slot_base(chosen));   /* 不返回 */
                }
            }
        }
    }

    /* ④ 到这里说明：有刷写请求 / 无可用镜像 / 决策或向量不可用 / 快路径装配失败。
     *    统一进诊断驻留——这是救援通道，装了 UDS 才有救砖的可能。 */
    g_boot_trace = 90U;                /* 90: 进诊断驻留 */
    boot_resident();

    return 0;                           /* 不可达 */
}
