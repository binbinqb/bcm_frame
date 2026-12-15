/*
 * @file    hal_osif_freertos_vectors.s
 * @brief   FreeRTOS 异常向量入口（**纯跳转，不建栈帧**）
 *
 * @details @section VEC_WHY 为什么必须是汇编跳转而不是 C 包装
 *          `startup_M014x.S` 的向量表用 CMSIS 名字，而 FreeRTOS IAR CM4F port
 *          提供的是 `xPortSysTickHandler` / `xPortPendSVHandler` / `vPortSVCHandler`
 *          —— 名字不同，必须有人把两者接起来。
 *
 *          接法有讲究：**不能用普通 C 函数包一层**。
 *          - PendSV 的入口直接读 `r14`（EXC_RETURN）的 bit4 判断是否用了浮点上下文，
 *            然后 `stmdb r0!, {r4-r11, r14}` 把它存进任务栈；
 *          - SVC 结尾用恢复出来的 EXC_RETURN 直接退出异常（`bx r14`）。
 *          一旦写成 C 函数，编译器会先 `PUSH {R7, LR}` 再 `BL`，
 *          `LR` 已被改成函数返回地址、`r14` 语义丢失，且压进 MSP 的栈帧
 *          不按 C 调用约定退栈 —— 上下文切换的正确性就被破坏了。
 *
 *          Debug 构建会如实生成 `PUSH/BL/POP`；Release 有时恰好被优化成 `B.W`，
 *          于是"看起来能用"。**正确性不能依赖优化档位**，所以这里固定用
 *          `B`（尾跳转：不改 LR、不压栈、不动 MSP）。
 *
 * @note    本文件只在 `CONFIG_OS_FREERTOS` 下编入（见 scripts/halmodel.py）。
 *          裸机侧不编，`SysTick_Handler` 由 `hal_systick_cvm014x.c` 提供，
 *          两者不会同时存在。
 *
 * @warning 修改本文件后必须重新反汇编 Debug/Release 两个镜像，
 *          确认向量处是 `B.W`（或 `B`）而不是 `PUSH`/`BL`。
 *
 * @author  binbina
 * @version 1.0.0
 */

#include <FreeRTOSConfig.h>

	RSEG    CODE:CODE(2)
	thumb

	EXTERN  xPortPendSVHandler
	EXTERN  vPortSVCHandler
	EXTERN  xPortSysTickHandler

	PUBLIC  PendSV_Handler
	PUBLIC  SVC_Handler
	PUBLIC  SysTick_Handler

/*-----------------------------------------------------------*/

/*
 * 三个向量都用尾跳转（B）转给 port。
 * B 不修改 LR（EXC_RETURN 保持原值）、不压栈、不切栈，语义上等价于
 * "这段代码就是 port 的第一条指令"。
 */

PendSV_Handler:
	B       xPortPendSVHandler

/*-----------------------------------------------------------*/

SVC_Handler:
	B       vPortSVCHandler

/*-----------------------------------------------------------*/

SysTick_Handler:
	B       xPortSysTickHandler

/*-----------------------------------------------------------*/

	END
