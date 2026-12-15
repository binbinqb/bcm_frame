/**
 * @file    boot_report.c
 * @brief   启动自检报告（HAL 段）—— debug 切面对 @ref hal_boot_report_hook 的覆盖实现
 *
 * @details 本文件是 **`debug` 横向切面**的一部分（module `debug.cmd`），
 *          以**强符号**覆盖 `hal_lifecycle.c` 的 `__weak hal_boot_report_hook`，
 *          从而在不改 HAL 一行代码的前提下接管 HAL 段的自检输出。
 *
 *          @section BR_WHY 为什么用"弱符号挂点"而不是"main 直接调"
 *          改造前，这些自检输出**写在 `task/main.c` 里**（`sh_print` / `hal_uart_write`
 *          共 25 处，穿插在 13 个初始化调用之间），造成两个后果：
 *          1. **分层泄漏** —— app 的 composition root 需要 `#include "sh.h"`，
 *             于是"debug 切面"再也切不掉（`docs/80` §5.4 的 7 条真违规之一）；
 *          2. **初始化序列被切碎** —— "顺序"这个 HAL 层内知识被打印割裂。
 *
 *          改用弱符号挂点后：
 *          - **依赖方向 = `debug → hal.contract`**（切面读 HAL）⇒ 分层正确；
 *          - **切面切除** ⇒ 回落空实现 ⇒ 零输出、零依赖、零 `#if`；
 *          - `app` 与 HAL 都**不需要知道**本文件存在。
 *
 *          @section BR_ORDER 输出顺序（**与改造前逐条一致**）
 *          ```
 *          [reset] cause: xxx      ← hal_uart_write
 *          [cmu] init OK/FAIL      ← hal_uart_write
 *          [systick] init OK/FAIL  ← hal_uart_write
 *          [tick] t0 -> t1, ...    ← sh_print（RTOS 轨打 n/a 说明）
 *          [wdg] start FAIL ...    ← sh_print（仅失败时）
 *          [wdg] #n ...            ← sh_print（逐路诊断）
 *          ```
 *          数据取自 @ref Hal_BootInfo 的只读快照（HAL 在 @ref Hal_Start 里填写），
 *          其余用 HAL 的**只读查询接口**（`hal_reset_get_cause` / `hal_wdg_get_cfg` ...）。
 *
 * @note    遵守 MISRA C:2012 Required 规则。
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.1 | 2026-10-26 | binbina | 建立修改记录，本次 shell 端口改由 hal_sh_port.h 解析、看门狗与 CAN 段按 CONFIG_WDG / CONFIG_CAN 条件编译 |
 * | V1.0.2 | 2026-10-26 | binbina | shell 迁至 middleware/shell：端口绑定改调 sh_port_init（参数宏 SH_PORT_UART），横幅改调 sh_banner，输出改调 sh_print；头文件改包含 sh_port.h / sh.h |
 * | V1.0.3 | 2026-11-03 | binbina | 新增 @ref BootReport_InitFailure：装配失败时用**轮询 UART** 直吐步骤名与返回码。起因是 `cantp` 配置被核心拒掉导致整机静默 —— 失败点早于 `board_attach`，shell 尚不可用，走 sh_print 会被静默丢弃 |
 *
 * @ingroup debug_cmd
 */

#include "hal.h"
#include "hal_reset.h"
#include "hal_uart.h"
#include "boot_report.h"    /* BootReport_InitFailure — 装配失败直吐（不经 shell） */

/* 观测口映射：本文件**不依赖 shell**（SHELL=off 的 Boot 也要能直吐）。
 * 优先跟随 shell 的端口选择（App 下同一根 UART，不重复占用）；
 * 无 shell 时按 CONFIG_UART_n 落到对应 hal_uartN。 */
#if defined(CONFIG_SHELL_PORT_UART_0)
#define BOOT_REPORT_UART   (&hal_uart0)
#elif defined(CONFIG_SHELL_PORT_UART_1)
#define BOOT_REPORT_UART   (&hal_uart1)
#elif defined(CONFIG_SHELL_PORT_UART_2)
#define BOOT_REPORT_UART   (&hal_uart2)
#elif defined(CONFIG_SHELL_PORT_UART_3)
#define BOOT_REPORT_UART   (&hal_uart3)
#elif defined(CONFIG_UART_0)
#define BOOT_REPORT_UART   (&hal_uart0)
#elif defined(CONFIG_UART_1)
#define BOOT_REPORT_UART   (&hal_uart1)
#elif defined(CONFIG_UART_2)
#define BOOT_REPORT_UART   (&hal_uart2)
#elif defined(CONFIG_UART_3)
#define BOOT_REPORT_UART   (&hal_uart3)
#else
#error "boot_report 没有可用观测 UART：请开启 CONFIG_UART_n"
#endif

#if defined(CONFIG_SHELL)
#include "sh_port.h"        /* sh_port_init / SH_PORT_UART — 仅 shell 切面装配用 */
#include "sh.h"             /* sh_print / sh_banner —— 切面内部依赖（debug.cmd → debug.shell） */
#endif
#if defined(CONFIG_WDG)
#include "hal_wdg.h"        /* hal_wdg_count / hal_wdg_get_cfg —— 逐路看门狗诊断（WDG 关闭时不编入） */
#endif
#if defined(CONFIG_CAN)
#include "hal_can_cmd.h"    /* hal_can_cmd_attach —— 装配段收尾：sniffer 挂接（CAN 关闭时不编入） */
#endif
#include "hal_log.h"        /* LOG_* —— 版本横幅（原 task/main.c，批 2b-γ 移交） */
#include "hal_clock.h"      /* hal_clock_get_freq(HAL_CLOCK_APB) —— 横幅要报 APB 频率 */

#include "autoconf.h"       /* CFG_USE_RTOS / CONFIG_* */
#include "version.h"        /* CONFIG_VERSION / CONFIG_VERSION_GIT（prebuild 注入） */

/** ASW 版本号兜底（与 task/main.c 同源；正常由 project.yaml 的 CCDefines 注入） */
#ifndef APP_SW_VERSION
#define APP_SW_VERSION  0x00010001UL
#endif

#include <stdint.h>
#include <string.h>


/**
 * @brief 版本 / 时钟横幅（原 `task/main.c`，批 2b-γ 随"装配段"移交切面）
 *
 * @details 内容是**构建信息 + 时钟实测**，属纯"上报"，且 `main.c` 为打印它必须
 *          `#include "hal_clock.h"` ⇒ 是 `app → hal.clock` 缺口之一。
 *          移交后：`main.c` 不再需要 `hal_clock.h`，`core_clk_hz` 改从
 *          @ref Hal_BootInfo 的只读快照取（不再由 main 传参）。
 *
 * @note  输出文本与顺序**与移交前逐条一致**。
 */
#if defined(CONFIG_SHELL)
static void BootReport_Version(void)
{
	const hal_boot_info_t *info   = Hal_BootInfo();
	uint32_t               apb_hz = 0U;

	(void)hal_clock_get_freq(HAL_CLOCK_APB, &apb_hz);

	LOG_INFO("\r\n[app] CVM014x BCM v%u.%u.%u built " __DATE__ " " __TIME__ "\r\n",
	         (unsigned int)((APP_SW_VERSION >> 16U) & 0xFFU),
	         (unsigned int)((APP_SW_VERSION >> 8U) & 0xFFU),
	         (unsigned int)(APP_SW_VERSION & 0xFFU));
	LOG_INFO("[app] git = %s\r\n", CONFIG_VERSION);
	LOG_INFO("[app] git full = %s\r\n", CONFIG_VERSION_GIT);
	LOG_INFO("[app] clk: core = %u Hz, apb = %u Hz (SOSC16M->PLL120M, APB=PLL/2)\r\n",
	         (unsigned int)((info != NULL) ? info->core_clk_hz : 0U),
	         (unsigned int)apb_hz);
}
#endif  /* CONFIG_SHELL */


/**
 * @brief 打印本次复位原因（诊断闭环：`rst swreset` 复位后应显示 SYS）
 */
static void BootReport_ResetCause(void)
{
	const char *cause = hal_reset_cause_str(hal_reset_get_cause());

	(void)hal_uart_write(BOOT_REPORT_UART, (const uint8_t *)"\r\n[reset] cause: ", 17U, NULL);
	(void)hal_uart_write(BOOT_REPORT_UART, (const uint8_t *)cause, (uint32_t)strlen(cause), NULL);
	(void)hal_uart_write(BOOT_REPORT_UART, (const uint8_t *)"\r\n", 2U, NULL);
}


/**
 * @brief 打印 CMU / 时基初始化结果（含时基自检）
 */
#if defined(CONFIG_SHELL)
static void BootReport_Timebase(const hal_boot_info_t *info)
{
	static const uint8_t cmu_ok[]      = "\r\n[cmu] init OK\r\n";
	static const uint8_t cmu_fail[]    = "\r\n[cmu] init FAIL\r\n";
	static const uint8_t tick_fail[]   = "\r\n[systick] init FAIL\r\n";
	static const uint8_t tick_ok[]     = "\r\n[systick] init OK\r\n";

	(void)hal_uart_write(BOOT_REPORT_UART,
	                     (info->cmu_ok != 0U) ? cmu_ok : cmu_fail,
	                     (uint32_t)((info->cmu_ok != 0U) ? sizeof(cmu_ok) : sizeof(cmu_fail)) - 1U,
	                     NULL);

	(void)hal_uart_write(BOOT_REPORT_UART,
	                     (info->systick_ok != 0U) ? tick_ok : tick_fail,
	                     (uint32_t)((info->systick_ok != 0U) ? sizeof(tick_ok) : sizeof(tick_fail)) - 1U,
	                     NULL);

	/* 时基自检结论 —— 裸机才做判定；RTOS 下明确说明"此处不做判定"，
	 * 避免把"调度器未启动"误读成"时基故障"（见 hal_systick.h 的 @warning）。 */
	if (info->tick_ok == 2U) {
		sh_print("\r\n[tick] n/a (RTOS: 时基=内核 tick, 此处调度器尚未启动)\r\n");
	} else {
		uint32_t delta = info->tick_t1 - info->tick_t0;

		sh_print("\r\n[tick] %u -> %u, delta=%u %s\r\n",
		             (unsigned)info->tick_t0, (unsigned)info->tick_t1,
		             (unsigned)delta, (delta >= 10U) ? "OK" : "FAIL");
	}
}
#endif  /* CONFIG_SHELL */


/**
 * @brief 打印"可降级子系统"的启动结果（H05）
 *
 * @details 这四项失败不停车（一路 I2C 起不来不该让整车不工作），但**必须留痕**：
 *          改造前它们的返回值被 `(void)` 丢弃，板上只表现为"某个功能不响应"，
 *          排查要靠猜。现在启动横幅里直接给出哪一路没就绪。
 * @param[in] info 启动自检快照
 * @note  只在**有降级**时打印，正常板的输出与改造前完全一致。
 */
#if defined(CONFIG_SHELL)
static void BootReport_Degraded(const hal_boot_info_t *info)
{
	if (info->degraded == 0U) {
		return;
	}
	sh_print("\r\n[degraded] 可降级子系统未完全就绪 (mask=0x%02X)\r\n",
	             (unsigned)info->degraded);
	if ((info->degraded & HAL_BOOT_DEGRADED_I2C) != 0U) {
		sh_print("  i2c  rc=%d\r\n", (int)(int8_t)info->i2c_rc);
	}
	if ((info->degraded & HAL_BOOT_DEGRADED_SPI) != 0U) {
		sh_print("  spi  rc=%d\r\n", (int)(int8_t)info->spi_rc);
	}
	if ((info->degraded & HAL_BOOT_DEGRADED_UART) != 0U) {
		sh_print("  uart rc=%d\r\n", (int)(int8_t)info->uart_rc);
	}
	if ((info->degraded & HAL_BOOT_DEGRADED_PWM) != 0U) {
		sh_print("  pwm  rc=%d\r\n", (int)(int8_t)info->pwm_rc);
	}
}
#endif  /* CONFIG_SHELL */


/**
 * @brief 打印看门狗启动结果 + 逐路诊断
 */
#if defined(CONFIG_WDG)
static void BootReport_Watchdog(const hal_boot_info_t *info)
{
	uint8_t w;
	uint8_t wn = hal_wdg_count();

	if ((hal_status_t)info->wdg_rc != HAL_OK) {
		/* 不停车: 外部 GPIO 看门狗仍然有效; 留痕后由下方逐路诊断给出细节 */
		sh_print("\r\n[wdg] start FAIL rc=%d (见逐路 cfg 诊断)\r\n", (int)info->wdg_rc);
	}

	/* 逐路打印使能状态。
	 * 当前内部 WDG 暂时关闭(bring-up 调试, 防反复复位), 仅外部 GPIO 看门狗在跑。
	 * 恢复内部 WDG 时把 cfg_wdg.c 中 [0].enabled 改回 true 即可。 */
	for (w = 0U; w < wn; w++) {
		const hal_wdg_cfg_t *wc = hal_wdg_get_cfg(w);

		if (wc == NULL) {
			continue;
		}
		if (wc->type == HAL_WDG_TYPE_INTERNAL) {
			if (wc->enabled) {
				sh_print("\r\n[wdg] #%u %s int=ON toval=%u cfg=%s",
				             (unsigned)w, wc->name,
				             (unsigned)hal_wdg_get_toval(w),
				             hal_wdg_is_cfg_ok(w) ? "OK" : "FAIL");
			} else {
				sh_print("\r\n[wdg] #%u %s int=OFF(暂时关闭)",
				             (unsigned)w, wc->name);
			}
		} else {
			sh_print("\r\n[wdg] #%u %s ext=%s",
			             (unsigned)w, wc->name,
			             wc->enabled ? "RUN" : "OFF");
		}
	}
}
#endif /* CONFIG_WDG */


/**
 * @brief HAL 段启动自检报告（**覆盖 `hal_lifecycle.c` 的弱符号**）
 *
 * @param[in] stage  阶段号；本实现只处理 @ref HAL_BOOT_STAGE_HAL，其余直接返回
 *
 * @note 调用点由 HAL 在 @ref Hal_Start 末尾触发（非 ISR 上下文）。
 */
void hal_boot_report_hook(hal_boot_stage_t stage)
{
	const hal_boot_info_t *info;

	/* ── 切面装配：shell 内核复位 + 端口绑定（docs/80 §5.4 修法①）─────
	 * 本文件是**最早的切面入口**（`Hal_Start` 末尾，早于 main 的任何 LOG_*），
	 * 故由它负责装配 —— 改造前该调用写在 `task/main.c`（§5.4 违规之一）。
	 * `sh_port_init` 是**纯赋值**（`s_uart = uart`）⇒ 幂等，
	 * 直接调用即可，**不需要状态位**（切面切除时本文件不编入，自然无需绑定）。
	 *
	 * ⚠ **顺序不能反，也不能省略 sh_init()**（2026-10-26 上板实测）：
	 *    `sh_init()` → `sh_io_init()` 才 `lwrb_init` TX 环并置 `s_tx_ready`。
	 *    只绑定不初始化时，`s_tx_ready == 0`；主循环第一圈 `sh_tx_drain()`
	 *    会把输出从"阻塞直写"切到"入环排队"，而未就绪的环**全部计入丢弃**
	 *    （`sh_tx_push` 的早退分支）。现象极像"串口坏了"：
	 *      - 上电 banner 正常（它发生在主循环之前，走直写）；
	 *      - 之后敲命令**没有任何回显、没有提示符、没有报错**；
	 *      - 但 RX 是好的（实测环形缓冲 w/r 都随输入前进）。
	 *    ⇒ 装配必须是 `sh_init()` 在前、`sh_port_init()` 在后。 */
#if defined(CONFIG_SHELL)
	(void)sh_init();
	(void)sh_port_init(SH_PORT_UART);
#endif

	/* ── 装配段收尾（由 composition root 触发，见 hal.h 的 @note）─────
	 * 两件**只有切面才知道**的事，改造前都写在 `task/main.c`：
	 *   ① `hal_can_cmd_attach()` —— 把 sniffer 挂到 CAN 驱动供 `can recv` 取历史帧。
	 *      改造前 main.c 为此 include 了 `hal_can_cmd.h`，是 §5.4 的**第 7 条违规**
	 *      ⇒ 按 §5.4 修法③ 移交切面（cmd 面自注册的等价形式）。
	 *      ⚠ **时序差**：由"CanIf 初始化后"移到"CAN 装配完成后" —— 仅影响
	 *        `can recv` 历史缓冲的起点（晚几毫秒），**不影响任何功能路径**
	 *        （sniffer 只服务交互式命令；`hal_can_cmd_attach` 本身幂等）。
	 *   ② `sh_banner()` —— shell 上电横幅 + 初始提示符（"shell 已就绪"）。
	 * 输出文本与顺序均不变（本函数自身不打印任何东西）。
	 */
	if (stage == HAL_BOOT_STAGE_ASSEMBLY) {
#if defined(CONFIG_SHELL)
		BootReport_Version();                  /* 版本/时钟横幅（原 task/main.c） */
#if defined(CONFIG_CAN)
		(void)hal_can_cmd_attach();            /* sniffer 挂接（SHELL=off 时 cmd 面不编入） */
#endif
		sh_banner();                           /* shell 上电横幅 + 初始提示符 */
#endif
		return;
	}

	if (stage != HAL_BOOT_STAGE_HAL) {
		return;
	}

	info = Hal_BootInfo();
	if (info == NULL) {
		return;
	}

	BootReport_ResetCause();
#if defined(CONFIG_SHELL)
	/* Timebase/Degraded 走 sh_print，随 shell 切面裁剪；ResetCause 是轮询
	 * UART 直吐，SHELL=off（Boot）下仍保留——复位原因是最基本的观测项。 */
	BootReport_Timebase(info);
	BootReport_Degraded(info);
#endif
#if defined(CONFIG_WDG)
	BootReport_Watchdog(info);
#endif
}

/* ================================================================
 * 装配失败报告（见 boot_report.h）
 * ================================================================ */

/**
 * @brief 把字符串追加到缓冲（**不写**结束符）
 * @param[out] dst 目标缓冲 @param[in] cap 总容量 @param[in] pos 当前写入位置
 * @param[in]  src 源串（NULL 视为空串）
 * @return 新的写入位置（始终满足 `pos < cap`）
 * @note 留 1 字节给调用方收尾 `'\0'`，故有效载荷上限是 `cap - 1`。
 */
static uint32_t br_append(char *dst, uint32_t cap, uint32_t pos, const char *src)
{
	while ((src != NULL) && (*src != '\0') && ((pos + 1U) < cap)) {
		dst[pos] = *src;
		pos++;
		src++;
	}
	return pos;
}

/**
 * @brief 把无符号十进制追加到缓冲（不写结束符）
 * @param[out] dst 目标缓冲 @param[in] cap 总容量 @param[in] pos 当前写入位置
 * @param[in]  value 待转换值
 * @return 新的写入位置
 * @note 自己转而不是用 `printf`：目标工程不链 stdio（体积 + 不可重入），
 *       且启动失败路径上**任何额外依赖都可能二次失败**。
 */
static uint32_t br_append_u32(char *dst, uint32_t cap, uint32_t pos, uint32_t value)
{
	char     tmp[10];
	uint32_t n = 0U;

	do {
		tmp[n] = (char)('0' + (value % 10U));
		value /= 10U;
		n++;
	} while ((value != 0U) && (n < (uint32_t)sizeof(tmp)));

	while ((n > 0U) && ((pos + 1U) < cap)) {
		n--;
		dst[pos] = tmp[n];
		pos++;
	}
	return pos;
}

void BootReport_InitFailure(const char *step, int32_t rc)
{
	char     buf[96];
	uint32_t pos;
	uint32_t mag;

	/* **不主动重初始化 UART**：`hal_init` 早期失败时外设时钟未必已使能，
	 * 在未就绪的时钟树上配寄存器可能引总线错误 —— 那是把"静默"换成"HardFault"，
	 * 比原问题更糟。`hal_uart_write` 自带未初始化保护（返回 NOT_INIT），
	 * 控制台没起来时本函数自然静默，这正是应得的语义。 */
	pos = br_append(buf, (uint32_t)sizeof(buf), 0U, "\r\n[boot] INIT FAILED: step=");
	pos = br_append(buf, (uint32_t)sizeof(buf), pos, (step != NULL) ? step : "?");
	pos = br_append(buf, (uint32_t)sizeof(buf), pos, " rc=");
	if (rc < 0) {
		pos = br_append(buf, (uint32_t)sizeof(buf), pos, "-");
		/* 先加 1 再取负，避开 INT32_MIN 直接取负的溢出（MISRA 有符号溢出） */
		mag = (uint32_t)(-(rc + 1)) + 1U;
	} else {
		mag = (uint32_t)rc;
	}
	pos = br_append_u32(buf, (uint32_t)sizeof(buf), pos, mag);
	pos = br_append(buf, (uint32_t)sizeof(buf), pos, "\r\n");
	/* 第二行是刻意加的：现场看到"只打印两行就没有提示符"时，能立刻分辨
	 * "装配中止"与"跑飞/HardFault"，不用再猜是什么让它停住的。 */
	pos = br_append(buf, (uint32_t)sizeof(buf), pos,
					"[boot] business halted (main spins; no shell attached)\r\n");

	buf[pos] = '\0';    /* br_append 系列不写结束符；pos ≤ sizeof-1 已由其保证 */
	/* 发送失败（NOT_INIT / TIMEOUT）忽略：本函数的职责是"尽量留下线索"，
	 * 不承诺送达，也不该因此把失败路径改成另一条。 */
	(void)hal_uart_write(BOOT_REPORT_UART, (const uint8_t *)buf, pos, NULL);
}

/** @} */
