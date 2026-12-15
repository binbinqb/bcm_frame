/**
 * @file    board_init.c
 * @brief   板级初始化装配表（EVK / CVM0146）
 *
 * @details 本文件只回答一件事：**上电后按什么顺序做什么，失败停在哪里**。
 *          具体做什么在 HAL / 板级模块里，本文件不实现任何硬件细节。
 *
 * @section BI_TABLE 为什么是一张表而不是一列直线代码
 * 直线代码看起来更简单，但它把"顺序"写死在函数体里：新增一步要改函数体、
 * 改注释、改文档；而**表**让"新增初始化"退化成"加一行"，且顺序一眼可见。
 * 代价是每个步骤必须同签名 —— 当前三个 HAL 阶段与将来的板级步骤都满足
 * `hal_status_t f(void)`，不满足的用一层薄包装（见 `board_attach_*`）。
 *
 * @section BI_FAIL 失败语义
 * - **原样透传**第一个失败步骤的错误码：不吞、不改写成 `HAL_ERR_HARDWARE`。
 *   改写的后果是现场只能看到"初始化失败"，不知道是时钟锁不上还是看门狗超时。
 * - **记录失败步骤名**（@ref board_init_failed_step）：给自检报告与将来的
 *   Det（T16d）用。不在这里打印 —— 打印是自检切面的事，装配层只报事实。
 * - **不重试、不降级**：HAL 契约规定致命项自行停车；本层不引入第二套重试策略。
 *
 * @note 幂等：重复调用直接返回 `HAL_OK`（装配是"做完即完成"的动作，
 *       再调一次不应重新初始化外设 —— 重初始化会清掉运行中的状态）。
 *
 * @author  binbina
 * @version V1.10.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | 1.0.0  | 2026-10-27 | binbina | 首版（T20a）：三段 HAL 初始化 + 装配段收尾改成表驱动 |
 * | V1.0.1 | 2026-10-27 | binbina | 按编码规范 8.5 修正版本号格式为 V主.次.修订（仅文件头注释，无功能变更） |
 * | V1.1.0 | 2026-10-27 | binbina | **新增装配步骤 `canif`**（T05/T07）：表里多一行 `board_canif_init()` 调 `CanIf_Init()`，注册 HAL 的收发入口。上一版注释"仅文件头注释，无功能变更"一句在本次**不成立**，故单列此条 |
 * | V1.2.0 | 2026-10-28 | binbina | **新增装配步骤 `pdur`**（T09）：`PduR_Init` + `LsduR_Init`，并把 LSduR 注册成 CanIf 的 IF 链路收发回调。顺序在 `canif` 之后、`can_start` 之前 |
 * | V1.3.0 | 2026-10-28 | binbina | **新增装配步骤 `com`**（T11 第一片）：`Com_Init` 并把 Com 注册成 PduR 的 COM 目的上层；在 `pdur` 之后（PduR 必须已初始化） |
 * | V1.4.0 | 2026-10-28 | binbina | **新增装配步骤 `selftest`**（CONFIG_SELFTEST）：框架自检初始化（心跳灯灭、ADC/按键起始状态）。放在 `board_attach` 之前——自检要观测的是"完整装配后的稳定运行" |
 * | V1.2.0 | 2026-10-27 | binbina | **新增装配步骤 `can_start`**：调 `hal_can_start_all()`。台架上电实测 `can list` 两路 `run=0` —— 全仓此前**无人调用**该函数，控制器一直停在 stop，`CanIf_Transmit` 恒返回 NOT_READY，一条报文都发不出去。位置在 `canif` 之后（`hal_can.h` 的合同顺序：注册回调 → 再 start） |
 * | V1.5.0 | 2026-11-01 | binbina | **新增装配步骤 `cantp`**（T14b）：`CantpBcm_Init`（校验映射/缓冲并注册 TP 链路），排 `com` 之后、`can_start` 之前；尚未上板验证 |
 * | V1.6.0 | 2026-11-01 | binbina | T16a：在 cantp 后登记 UDS；最大间隔 5 ms |
 * | V1.7.0 | 2026-11-01 | binbina | **切换 UDS 实现**：`UdsBcm_Init`（自研核心）→ `UdsRefBcm_Init`（参考中间件移植），开关 `CONFIG_UDS` → `CONFIG_UDS_REF`。装配位置不变；旧核心已删除 |
 * | V1.8.0 | 2026-11-02 | binbina | **修正装配顺序（上板实测）**：`cantp`/`uds` 从 `com` 之后移到 `can_start` **之后**。`CantpBcm_Init` 校验 `hal_can_is_initialized()`，而 `initialized` 在 `hal_can_start_all()` 里才置位 ⇒ 原顺序必然返回 `HAL_ERR_NOT_READY`，`board_init` 停在 `main` 的 `for(;;)`（现象：启动日志停在 `[tick]`、无 shell；编译/主机用例/镜像验收全绿，照不出来） |
 * | V1.9.0 | 2026-11-02 | binbina | 接入 Det：装配步骤失败时上报一条（instance_id=步骤下标，error_id=错误码正值）。失败即中止，属一次性事件 |
 * | V1.10.0 | 2026-11-02 | binbina | T17：新增装配步骤 `nvm`（Fee_Configure + Nvm_Configure，只做同步的布局绑定校验，不等初始化完成）。**失败不中止装配**：BCM 核心业务不读 NvM，存储层坏掉应退化为默认值继续跑，整机不启动属更坏结果；改为记 Det（instance=0xFF 表非步骤失败）留痕。include 归位到文件头，实现移到 static 实现区 |
 * | V1.11.0 | 2026-11-03 | binbina | **补 `Nvm_ReadAll`（上板实测）**：`Nvm_Configure` 只建块表与队列、不读盘，原实现漏了触发全块读取 ⇒ 13 个块永远停在 UNINT，业务读到的是 RAM 默认值。现象极具欺骗性——`nvm` 显示 IDLE、命令全部可用、块表尺寸正确、编译与门禁全绿，只有比对块状态才看得出来。只入队不等结果，避免堵死装配 |
 * | V1.11.1 | 2026-11-03 | binbina | 独立 EVK F2 测试配置按开关登记装配步骤 |
 *
 * @ingroup board
 */

#include "board.h"
#include "autoconf.h"   /* CONFIG_* —— 本文件暂未分支，但板级扩展一定会用到 */
#include "hal.h"        /* Hal_EarlyInit / Hal_Init / Hal_Start / hal_boot_report_hook */
#if defined(CONFIG_CANIF)
#include "canif.h"      /* CanIf_Init —— 注册 HAL 的收发入口 */
#include "det.h"        /* Det_ReportError —— 装配步骤失败时留一条可查的记录 */
#endif
#if defined(CONFIG_CAN)
#include "hal_can.h"    /* hal_can_start_all —— 进入正常模式 */
#endif
#if defined(CONFIG_PDUR)
#include "pdur.h"       /* PduR_Init —— 路由表就绪 */
#include "lsdur.h"      /* LsduR_Init —— 下层分诊 */
#endif
#if defined(CONFIG_CANTP)
#include "cantp_port_bcm.h"
#endif
#if defined(CONFIG_UDS_REF)
#include "uds_ref_bcm.h"
#endif
#if defined(CONFIG_COM)
#if defined(BCM_F2_TEST_ROUTES)
#include "board_f2.h"
#endif
#include "com.h"        /* Com_Init / Com_RxIndication —— PDU 调度与超时监督 */
#endif
#if defined(CONFIG_SIG)
#include "sig.h"        /* Sig_Init —— 帧级绑定解析（要查 Com 表下标） */
#endif
#if defined(CONFIG_IOHWAB)
#include "iohwab.h"     /* IoHwAb_Init —— 本地 I/O（必须在 Rte_Init 之前写安全值） */
#endif
#if defined(CONFIG_RTE)
#include "rte.h"        /* Rte_Init —— 端口层（要在 Sig 之后装载已提交副本） */
#endif
#if !defined(CONFIG_BOOTLOADER)
#include "boot_confirm.h"    /* BootConfirm_Init —— 试运行确认（Boot 不确认自己） */
#endif
#include "boot_report.h"     /* BootReport_InitFailure —— 装配失败直吐（不经 shell）；
                              * 调用点无条件（见下），include 不得放进 SELFTEST 守卫 */
#if defined(CONFIG_SELFTEST)
#include "board_selftest.h"   /* 心跳/按键/ADC —— 框架稳定性观测 */
#endif
#if defined(CONFIG_NVM)
#include "nvm.h"        /* Nvm_Configure —— 块表 + 作业队列 */
#include "nvm_cfg.h"    /* nvm —— NvM 顶层对象（cfg 层唯一真源） */
#include "fee.h"        /* Fee_Configure / Fee_GetStatus —— 扇区层 */
#include "fee_cfg.h"    /* fee —— Fee 顶层对象 */
#endif

/** @brief 一个装配步骤：名字（用于失败定位）+ 动作 */
typedef struct {
    const char  *name;   /**< 步骤名，失败时原样上报（静态字符串） */
    hal_status_t (*run)(void); /**< 动作；返回非 HAL_OK 即中止后续步骤 */
} board_init_step_t;

/* 前置声明：接缝挂接也是表里的一行，故定义放在表后（与"新增一步=加一行"一致） */
static hal_status_t board_attach(void);
#if defined(CONFIG_CANIF)
static hal_status_t board_canif_init(void);
#endif
#if defined(CONFIG_PDUR)
static hal_status_t board_pdur_init(void);
#endif
#if defined(CONFIG_COM)
static hal_status_t board_com_init(void);
#endif
#if defined(CONFIG_SIG)
static hal_status_t board_sig_init(void);
#endif
#if defined(CONFIG_IOHWAB)
static hal_status_t board_iohwab_init(void);
#endif
#if defined(CONFIG_RTE)
static hal_status_t board_rte_init(void);
#endif
#if defined(CONFIG_SELFTEST)
static hal_status_t board_selftest_init_step(void);
#endif
#if defined(CONFIG_CAN)
static hal_status_t board_can_start(void);
#endif
#if defined(CONFIG_NVM)
static hal_status_t board_nvm_init(void);
#endif

/**
 * @brief 装配顺序表（**唯一真源**）
 *
 * @details 顺序不是随便排的，改序前先读这段：
 *          1. `Hal_EarlyInit` —— 复位原因锁存。必须最先，晚于任何外设动作
 *             就会把"这次是看门狗复位"读成上电复位；
 *          2. `Hal_Init` —— 时钟 / 中断 / 引脚 / 已选外设。它假设复位原因已知；
 *          3. `Hal_Start` —— 时钟监测 / 时基 / 看门狗 / 启动自检。它假设
 *             引脚与外设已就绪（时基要 SysTick，看门狗要时钟）；
 *          4. `board_attach` —— 板级接缝（自检横幅、命令 sniffer）。必须最后：
 *             它要读前三步填好的运行状态。
 *
 * @warning 不要把外设专用初始化插到 `Hal_Start` 之前：那些外设的时钟与引脚
 *          归 `Hal_Init` 管，提前调用是在未就绪的时钟树上配置寄存器。
 * @note    加一步 = 加一行。新增的板级步骤（收发器进 NORMAL、电源使能）
 *          也走这张表，**不要**在 `board_init` 里再写直线代码。
 */
static const board_init_step_t s_init_steps[] = {
    { "hal_early",    Hal_EarlyInit },
    { "hal_init",     Hal_Init      },
    { "hal_start",    Hal_Start     },
#if defined(CONFIG_NVM)
    { "nvm",          board_nvm_init },
#endif
#if defined(CONFIG_CANIF)
    /* CanIf 必须在 HAL 之后、接缝之前：它要注册 HAL 的收发入口，
     * 而接缝（自检/命令挂接）会读 CanIf 的状态。 */
    { "canif",        board_canif_init },
#endif
#if defined(CONFIG_PDUR)
    /* 路由必须在 CanIf 之后（要拿它的 PduId 空间）、start 之前（第一帧就可能
     * 到达；链路没挂好时该帧会被记进 CanIf 的 rx_no_link，看着像"没接上"）。 */
    { "pdur",         board_pdur_init  },
#endif
#if defined(CONFIG_COM)
    /* Com 注册到 PduR 的 COM 目的：必须在 pdur 之后（PduR 会清空上层登记表）。 */
    { "com",          board_com_init   },
#if defined(BCM_F2_TEST_ROUTES)
    { "f2", BoardF2_Init },
#endif
#endif
#if defined(CONFIG_SIG)
    /* Signal Binding 在 com 之后：Init 要按 PDU 查 Com 的 RX/TX 表下标；
     * 在 can_start 之前没有坏处，但必须在业务任务跑起来之前完成。 */
    { "sig",          board_sig_init   },
#endif
#if defined(CONFIG_IOHWAB)
    /* IoHwAb 在 rte 之前：它要把所有输出写成 safe_value（上电安全），
     * 之后 Rte_Init 才开放端口。顺序反了的表现是"上电瞬间灯闪一下"。 */
    { "iohwab",       board_iohwab_init },
#endif
#if defined(CONFIG_RTE)
    /* RTE 必须在 sig 之后：Rte_Init 要从 Sig 影子装载"已提交副本"。
     * 顺序错了的表现是"第一次提交把整帧写成 0"（副本没装载就被当基线）。 */
    { "rte",          board_rte_init   },
#endif
#if defined(CONFIG_CAN)
    /* ★ 控制器 start **必须**在 CanIf_Init 之后（hal_can.h 的合同顺序）：
     *   init 只配硬件与注册回调，start 才进正常模式。反过来的话，从 start
     *   到注册之间的帧会因为"无消费者"被丢弃（diag.rx_drop_nocb 增长）。
     *
     * ⚠ 这一步曾经漏掉：整个工程没有任何地方调 hal_can_start_all，
     *   上电后控制器一直是 stop —— `CanIf_Transmit` 恒返回 HAL_ERR_NOT_READY，
     *   一条报文都发不出去，而编译、主机用例、`canif list` 全都正常。
     *   台架上表现为"必须手敲 can mode 0 start 才有反应"。
     *   这类"少一行就整车不通"的装配项，只能靠板级用例兜住。 */
    { "can_start",    board_can_start },
#endif
#if defined(CONFIG_CANTP)
    /* ★ cantp 必须在 can_start **之后**（2026-11-02 上板实测修正）。
     *   `CantpBcm_Init` 开头校验 `hal_can_is_initialized(ch0)`，而本项目的
     *   `hal_can_start_all()` 把 init 与 start 绑在一起 —— `initialized`
     *   是在 can_start 这一步才置位的。排在它之前 ⇒ 返回 HAL_ERR_NOT_READY
     *   ⇒ `board_init` 直接停在 main 的 `for(;;)`，现象是"启动日志停在
     *   `[tick] ... OK`，没有 shell 提示符"，而编译、主机用例、镜像验收全绿
     *   （主机桩里 `hal_can_is_initialized` 恒真，照不出这个顺序问题）。
     *   代价：can_start 到 cantp 注册 TP 链路之间有几微秒窗口，期间到达的
     *   诊断首帧会被 CanIf 记成 `rx_no_link` —— 上电瞬态，可接受。 */
    { "cantp",        CantpBcm_Init },
#endif
#if defined(CONFIG_UDS_REF)
    /* UDS 依赖 cantp（RegisterApp/SetAppOwner），必须跟在它后面。 */
    { "uds",          UdsRefBcm_Init },
#endif
#if defined(CONFIG_SELFTEST)
    /* 自检放在最后：它要观测的是"完整装配之后"的运行状态 */
    { "selftest",     board_selftest_init_step },
#endif
    { "board_attach", board_attach  },
};

/** @brief 第一个失败步骤的名字（NULL = 未失败） */
static const char *s_failed_step;

/** @brief 已装配标志（幂等用） */
static uint8_t s_board_inited;

/**
 * @brief 板级接缝挂接：装配段收尾
 *
 * @details 只有装配方知道"何时算装完"，所以这里显式通知 HAL：
 *          shell 横幅、CAN sniffer 等"上电一次性"动作挂在这个阶段回调里
 *          （实现见 `boot_report.c` 的 `hal_boot_report_hook` 覆盖）。
 * @note 返回 `HAL_OK` 是"通知已发出"，不代表被通知方做了什么 ——
 *       钩子是弱符号，没有接管者时为空实现。这是刻意的：装配层不该
 *       依赖调试切面是否存在。
 */
#if defined(CONFIG_CANIF)
/**
 * @brief CanIf 装配：校验 PDU 表并注册 HAL 的收发入口
 * @return CanIf_Init 的返回值（配置非法 / 确认入口已被占用都会在这里暴露）
 * @note  失败即整机不开放业务 —— 一张配错的 PDU 表会让"某条报文永远发不出去"，
 *        而这种缺陷在运行期极难与"总线问题"区分开。
 */
static hal_status_t board_canif_init(void)
{
    return CanIf_Init();
}

#if defined(CONFIG_PDUR)
/**
 * @brief PduR/LSduR 装配：初始化路由表并把 LSduR 挂成 CanIf 的 IF 链路
 *
 * @details 两步顺序不能反：LSduR 分诊后会立刻调到 PduR，PduR 没 Init 时
 *          统计与表指针都是空的。注册失败（链路号非法/回调为空）必须让装配停住，
 *          否则表现是"CanIf 收得到、上层永远收不到"，且计数全 0。
 */
static hal_status_t board_pdur_init(void)
{
    hal_status_t rc;

    rc = PduR_Init();
    if (rc != HAL_OK) {
        return rc;
    }
    rc = LsduR_Init();
    if (rc != HAL_OK) {
        return rc;
    }
    rc = CanIf_RegisterRxLink(CANIF_LINK_IF, LsduR_RxIndication);
    if (rc != HAL_OK) {
        return rc;
    }
    return CanIf_RegisterTxConfirm(CANIF_LINK_IF, LsduR_TxConfirmation);
}
#endif

#if defined(CONFIG_COM)
/**
 * @brief Com 装配：初始化调度器并注册为 PduR 的 COM 上层
 * @return 任一步失败都让装配停住（否则"帧路由到了但没人接"，计数只在 PduR 里涨）
 */
static hal_status_t board_com_init(void)
{
    hal_status_t rc;

    rc = Com_Init();
    if (rc != HAL_OK) {
        return rc;
    }
    return PduR_RegisterUpper(PDUR_DEST_COM, Com_RxIndication, Com_TxConfirmation);
}
#endif

#if defined(CONFIG_SIG)
/**
 * @brief 信号绑定装配：解析 绑定→Com 表下标，装载 TX 影子初值
 * @return 配置漂移（PDU 在 Com 表里找不到/重复绑定）直接让装配停住——
 *         带病继续跑只会表现为"某个信号永远是初值"，比停下来更难查。
 */
static hal_status_t board_sig_init(void)
{
    return Sig_Init();
}
#endif

#if defined(CONFIG_IOHWAB)
/**
 * @brief 本地 I/O 装配：校验三表 + 把所有输出写成安全值
 * @return 配置漂移（越界 / 方向与路径不符 / 诊断要求超出硬件能力）直接让装配停住
 * @note   `diag_faults` 超出 `capability` 时**拒绝启动**是故意的：
 *         假装有诊断比不启动更危险（故障时没人知道）。
 */
static hal_status_t board_iohwab_init(void)
{
    return IoHwAb_Init();
}
#endif

#if defined(CONFIG_RTE)
/**
 * @brief RTE 装配：装载已提交副本（从 Sig 影子取初值）
 * @return 失败即停：副本没装载就会把"第一次提交"当成基线，整帧被写成 0。
 * @note   `Rte_Init` 只允许成功一次（重复调用返回 E_STATE），
 *         所以装配表本身也必须只跑一次（board_init 已幂等）。
 */
static hal_status_t board_rte_init(void)
{
    Rte_StatusType st = Rte_Init();

    return (st == RTE_OK) ? HAL_OK : HAL_ERR_PARAM;
}
#endif

#if defined(CONFIG_SELFTEST)
/**
 * @brief 自检装配：清统计、心跳灯置灭
 *
 * @note 自检失败**不让装配停住**：它的目的是观测框架，不是成为框架的启动条件。
 *       真出了 ADC 初始化问题，`stab` 里的 `adc err` 会涨，比"整机不启动"更好查。
 */
static hal_status_t board_selftest_init_step(void)
{
    (void)board_selftest_init();
    return HAL_OK;
}
#endif
#endif

#if defined(CONFIG_CAN)
/**
 * @brief 启动所有已配置的 CAN 控制器（进入正常模式）
 * @return 首个失败通道的错误码；全部成功返回 HAL_OK
 * @retval HAL_ERR_NOT_READY init 未完成
 * @retval HAL_ERR_TIMEOUT   模式转换超时（控制器可能异常）
 * @note  失败即整机不开放业务：CAN 停了而系统"看起来在跑"，比不启动更难查。
 *        恢复策略不由装配层决定（那是 CanSm 的职责，T18）。
 */
static hal_status_t board_can_start(void)
{
    return hal_can_start_all();
}
#endif

#if defined(CONFIG_NVM)
/**
 * @brief NvM/Fee 装配：绑定布局并切入初始化状态机
 *
 * @return 恒返回 HAL_OK —— **本步失败不中止装配**，理由见下
 *
 * @note **本步只做同步校验，不等初始化完成。** Fee 的初始化是状态机，
 *       要靠 `Fee_MainFunction` 推进；在这里轮询等待会把装配堵死，
 *       而且失败原因反而看不清（超时掩盖真实错误码）。
 * @note 因此这里能抓到的只有**布局绑定立即失败**这一类（分区越界、格式版本不认）。
 *       真正的首次读取失败要等周期项跑起来后由 `Fee_GetStatus`/`nvm` 命令暴露。
 *
 * @note **为什么不像 CanIf/Com 那样失败即中止**：BCM 的核心业务（灯光、雨刮、
 *       门锁）不读 NvM，参数只是个性化配置。存储层坏掉时退化成 RAM 默认值，
 *       车还能开；而整机不启动是**更坏**的结果 —— 变砖，且现场无法救。
 *       对比：CanIf/Com 配错必须中止，因为那会让"系统在跑但什么都不响应"，
 *       比不启动更难查。
 * @note 不中止**不等于静默**：这里记一条 Det，`nvm`/`fee` 命令会显示 ERROR 状态。
 *       instance_id 用 0xFF 表示"非装配步骤失败"—— 它不占步骤下标，
 *       避免与装配循环里 `instance_id = 步骤下标` 的记录混淆。
 */
static hal_status_t board_nvm_init(void)
{
    /* 用变量承载错误码再取绝对值：直接写 (HAL_ERR_HARDWARE < 0) 是常量表达式，
     * MSVC 会报 C4127（条件恒真），而 IAR 可能类似。 */
    hal_status_t rc = HAL_ERR_HARDWARE;

    Fee_Configure(&fee);
    Nvm_Configure(&nvm);

    /* ★ 触发一次全块读取。**Nvm_Configure 只建块表与队列，它不会去读盘。**
     *   少了这一句，13 个块会一直停在 UNINT：业务侧读到的永远是 RAM 默认值，
     *   而 `nvm` 状态机照常显示 IDLE、所有命令都能用、镜像与门禁全绿 ——
     *   表象上"存储正常"，实际上一条持久化数据都没生效（2026-11-03 上板实测）。
     *
     *   这里只入队、不等结果：Fee 自己的初始化也要靠周期推进（见 @ref board_nvm_poll），
     *   在装配阶段轮询等待会把整机启动堵死。读取结果由 `nvm blk` 的块状态暴露。 */
    (void)Nvm_ReadAll(&nvm);

    if (Fee_GetStatus(&fee) == FEE_STATUS_ERROR) {
        Det_ReportError((uint16_t)DET_MOD_BOARD, 0xFFU, 0U,
                        (uint16_t)((rc < 0) ? -(int32_t)rc : (int32_t)rc));
    }
    return HAL_OK;
}
#endif

static hal_status_t board_attach(void)
{
    hal_boot_report_hook(HAL_BOOT_STAGE_ASSEMBLY);
    return HAL_OK;
}

const char *board_init_failed_step(void)
{
    return s_failed_step;
}

hal_status_t board_init(void)
{
    uint32_t i;

    if (s_board_inited != 0U) {
        return HAL_OK;      /* 幂等：装配只做一次 */
    }

    for (i = 0U; i < (uint32_t)(sizeof(s_init_steps) / sizeof(s_init_steps[0])); i++) {
        hal_status_t rc = s_init_steps[i].run();

        if (rc != HAL_OK) {
            s_failed_step = s_init_steps[i].name;
            /* **先把线索吐出去，再留痕**：失败点可能早于 shell 就绪
             * （`board_attach` 是最后一步），此时 `sh_print` 会被静默丢弃。
             * `BootReport_InitFailure` 走轮询 UART，不依赖 shell/中断，
             * 是这类"板子像死了"场景唯一可靠的出口。 */
            BootReport_InitFailure(s_failed_step, (int32_t)rc);
            /* 装配失败是**一次性事件**（失败即中止后续步骤），逐条记录不会刷屏。
             * instance_id 用步骤下标而不是名字：Det 只存数值，而"第几步"足以
             * 与 s_init_steps[] 对上；名字留给 board_init_failed_step 与启动日志。
             * 错误码存正值，与 iohwab 的命令面口径一致（HAL 是负值域）。 */
            Det_ReportError((uint16_t)DET_MOD_BOARD, (uint8_t)i, 0U,
                            (uint16_t)((rc < 0) ? -(int32_t)rc : (int32_t)rc));
            return rc;      /* 原样透传：不改写成通用错误码 */
        }
    }

#if !defined(CONFIG_BOOTLOADER)
    /* 装配全部成功才谈"试运行确认"：本槽若是 PENDING，从这里开始计时。
     * 放在装配之后、主循环之前——半初始化的系统不该被确认成"健康"。 */
    BootConfirm_Init();
#endif

    s_board_inited = 1U;
    s_failed_step  = NULL;
    return HAL_OK;
}
