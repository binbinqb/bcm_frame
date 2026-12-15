/**
 * @file    hal_can_cmd.c
 * @brief   CAN Shell 调试命令(CVM014x) — 仅 MCU 侧 FlexCAN
 * 用法:
 * can list                            列通道: 名/实例/started/波特率/MB/收发计数
 * can send <ch> <id> <dlc> <d0..dn>   发一帧(id/data 十六进制, 兼容 0x 前缀;
 * id 自动判 11/29 位)
 * can recv [ch] [n]                   从后台缓冲取最近 n 帧打印(默认 10, 纯文本)
 * can mode <ch> <start|stop>          启停通道(仅 MCU 控制器, 不动收发器)
 * can diag <ch>                       详细诊断(收发/丢帧/错误/last_error)
 * can reg <ch>                        关键寄存器实时值 + 位域分解 + 超时快照
 * (定位"引擎为什么不发帧"的核心手段)
 * @author  binbina
 * @version V1.2.3
 *
 * @par 修改记录
 * | 版本  | 日期       | 作者    | 变更说明 |
 * |-------|------------|---------|----------|
 * | 1.1.0 | 2026-10-27 | binbina | 按评审 §5 修规范欠项：`can_dbg_of` 的 switch 子句改为"每分支一条语句 + break"；diag 输出补 `rx_nocb`（无消费者丢弃）与 `tx_cancel`（stop 取消）；`can send` 注明 ID 类型由命令层按数值推断（HAL 层已改为显式 `id_type`） |
 * | 1.2.0 | 2026-10-27 | binbina | T02：sniffer 改收 `hal_can_rx_event_t`（接口变更），ring 条目补齐 MB 号与 ISR 观测时刻，`can recv` 行尾追加 `mb=` / `t=`（前缀格式不变） |
 * | V1.2.1 | 2026-12-15 | binbina | 删除本地 parse_num，改用 sh_parse_u32_auto/sh_parse_hex 严格解析；非数字参数明确报错，不再静默回落默认值 |
 * | V1.2.2 | 2026-12-15 | binbina | 后台帧捕获环改用 lwrb，保持 64 条容量与满丢最旧语义 |
 * | V1.2.3 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_can.h"
#include "hal_can_cmd.h"
#include "../hal_can_cvm014x_dbg.h"   /* 平台寄存器级调试契约（仅命令面用）；本文件在 cmd/ 下一级，故用相对路径（该头留在 src/hal/can/，3 个 HAL 实现也引用它） */
#include "sh.h"
#include "autoconf.h"                 /* CONFIG_CAN_n —— 实例级门控（关闭的实例不编，命令面不能引用） */
#include "lwrb.h"
#include <string.h>
#include <stdint.h>

#define CAN_CMD_RXBUF_LEN   64U     /**< 缓冲帧数(64×~19B ≈ 1.2KB) */

/** @brief ring 缓冲条目(含来源通道/MB/观测时刻, 因 hal_can_frame_t 不带这些) */
typedef struct {
    uint32_t         rx_at_ms; /**< ISR 观测时刻(ms) —— 打印时用于区分"到达"与"现在" */
    uint8_t          ch;       /**< 来源通道(bus->obj.instance) */
    uint8_t          mb;       /**< 来源硬件 RX 邮箱号(控制器内编号) */
    hal_can_frame_t  frame;    /**< 帧数据 */
} can_cmd_rxbuf_entry_t;

/** @brief lwrb 最多可用 size-1 字节，尾字节保持 64 条容量 */
typedef struct {
    can_cmd_rxbuf_entry_t items[CAN_CMD_RXBUF_LEN];
    uint8_t               guard;
} can_cmd_rxbuf_store_t;

static can_cmd_rxbuf_store_t s_rxbuf;      /**< 固定容量条目存储 */
static lwrb_t                s_rxring;     /**< 后台帧环形缓冲 */
static uint8_t               s_attached = 0U;  /**< sniffer 是否已注册(幂等) */

/**
 * @brief ring 推入一条接收事件
 * @param ev 接收事件(不得为 NULL)；内容在调用内复制，不保存指针
 */
static void can_cmd_rxbuf_push(const hal_can_rx_event_t *ev)
{
    can_cmd_rxbuf_entry_t e;

    e.rx_at_ms = ev->rx_at_ms;
    e.ch       = ev->controller;
    e.mb       = ev->mb;
    e.frame    = ev->frame;

    /* 满则丢最旧一条：按整条跳过，避免半条错位 */
    if (lwrb_get_free(&s_rxring) < sizeof(e)) {
        (void)lwrb_skip(&s_rxring, sizeof(e));
    }
    (void)lwrb_write(&s_rxring, &e, sizeof(e));
}

/**
 * @brief sniffer 回调(注册为各通道 RX 消费者之一)
 * @param event 接收事件(控制器 + MB + 观测时刻 + 帧)
 */
static void can_cmd_sniff_cb(const hal_can_rx_event_t *event)
{
    if (event != NULL) {
        can_cmd_rxbuf_push(event);
    }
}

/**
 * @brief 注册 sniffer 回调到所有通道(仅一次)
 * @retval HAL_OK 成功
 * @note 应在 hal_can_start_all() 之后、主循环之前调用。
 */
hal_status_t hal_can_cmd_attach(void)
{
    uint8_t i;
    uint8_t n = hal_can_get_ch_count();

    if (s_attached != 0U) {
        return HAL_OK;   /* 幂等 */
    }
    if (lwrb_init(&s_rxring, &s_rxbuf, sizeof(s_rxbuf)) == 0U) {
        return HAL_ERR_HARDWARE;
    }
    for (i = 0U; i < n; i++) {
        hal_can_t *bus = hal_can_get_ch(i);
        if (bus != NULL) {
            hal_can_set_rx_callback(bus, can_cmd_sniff_cb);
        }
    }
    s_attached = 1U;
    return HAL_OK;
}

/**
 * @brief 校验通道下标并返回 bus
 * @param arg 通道下标字符串（十进制，兼容 0x 前缀）
 * @param idx 输出: 解析后的下标
 * @return bus 指针; 非法返回 NULL(已打印错误)
 */
static hal_can_t *can_cmd_pick_ch(const char *arg, uint8_t *idx)
{
    uint32_t   v;
    hal_can_t *bus;

    if (!sh_parse_u32_auto(arg, &v) || (v >= (uint32_t)hal_can_get_ch_count())) {
        hal_sh_print("can: ch out of range (0~%u)\r\n",
                     (hal_can_get_ch_count() > 0U)
                         ? (unsigned int)(hal_can_get_ch_count() - 1U) : 0U);
        return NULL;
    }
    bus = hal_can_get_ch((uint8_t)v);
    if (bus == NULL) {
        hal_sh_print("can: ch%u has no bus\r\n", (unsigned int)v);
        return NULL;
    }
    *idx = (uint8_t)v;
    return bus;
}

/**
 * @brief 打印一帧(纯文本一行)
 * @param e 接收条目(通道 + MB + 观测时刻 + 帧)
 */
static void can_cmd_print_frame(const can_cmd_rxbuf_entry_t *e)
{
    const hal_can_frame_t *frame = &e->frame;
    uint8_t i;

    hal_sh_print("[ch=%u id=0x%X %s dlc=%u mb=%u t=%u]",
                 (unsigned int)e->ch,
                 (unsigned int)frame->id,
                 (frame->id_type == HAL_CAN_ID_EXT) ? "ext" : "std",
                 (unsigned int)frame->dlc,
                 (unsigned int)e->mb,
                 (unsigned int)e->rx_at_ms);
    for (i = 0U; i < frame->dlc; i++) {
        hal_sh_print(" %02X", (unsigned int)frame->data[i]);
    }
    hal_sh_print("\r\n");
}

/** @brief can list — 列所有通道状态(波特率/RX 滤波表来自 cfg_can) */
static void can_cmd_list(void)
{
    uint8_t i;
    uint8_t n = hal_can_get_ch_count();

    hal_sh_print("can channels (%u):\r\n", (unsigned int)n);
    for (i = 0U; i < n; i++) {
        hal_can_t              *bus = hal_can_get_ch(i);
        const hal_can_mb_cfg_t *mb  = hal_can_get_ch_mb(i);
        hal_can_diag_t          diag;

        if (bus == NULL) {
            hal_sh_print("[%u] %-10s (no bus)\r\n",
                         (unsigned int)i, hal_can_get_ch_name(i));
            continue;
        }
        hal_can_get_diag(bus, &diag);
        hal_sh_print("[%u] %-10s CAN%u run=%u baud=%u rxmb=%u txmb=%u fifo=%u "
                     "rx=%u tx=%u drop=%u\r\n",
                     (unsigned int)i,
                     hal_can_get_ch_name(i),
                     (unsigned int)bus->obj.instance,
                     (unsigned int)bus->started,
                     (mb != NULL) ? (unsigned int)mb->baudrate      : 0U,
                     (mb != NULL) ? (unsigned int)mb->rx_filter_num : 0U,
                     (mb != NULL) ? (unsigned int)mb->tx_mb_num     : 0U,
                     (mb != NULL) ? (unsigned int)(mb->fifo_enable ? 1U : 0U) : 0U,
                     (unsigned int)diag.rx_count,
                     (unsigned int)diag.tx_count,
                     (unsigned int)diag.rx_drop_count);
    }
    hal_sh_print("(trcv mode: use 'trcv list')\r\n");
}

/**
 * @brief can recv [ch] [n] — 从后台缓冲取帧打印
 * @param argc 参数个数
 * @param argv 参数数组(argv[2]=通道可选, argv[3]=条数可选)
 */
static void can_cmd_recv(int argc, char *argv[])
{
    int32_t  ch = -1;
    int32_t  n  = 10;
    uint8_t  printed = 0U;

    if (argc >= 3) {
        uint32_t v;

        if (!sh_parse_u32_auto(argv[2], &v) ||
            (v >= (uint32_t)hal_can_get_ch_count())) {
            hal_sh_print("can: ch out of range\r\n");
            return;
        }
        ch = (int32_t)v;
    }
    if (argc >= 4) {
        uint32_t v;

        if (!sh_parse_u32_auto(argv[3], &v) || (v == 0U) ||
            (v > (uint32_t)INT32_MAX)) {
            hal_sh_print("can: bad count '%s'\r\n", argv[3]);
            return;
        }
        n = (int32_t)v;
    }

    /* 取走即消费: 弹栈到指定通道匹配且达 n 条为止 */
    while (lwrb_get_full(&s_rxring) >= sizeof(can_cmd_rxbuf_entry_t)) {
        can_cmd_rxbuf_entry_t e;

        if (lwrb_read(&s_rxring, &e, sizeof(e)) != sizeof(e)) {
            break;
        }
        if ((ch >= 0) && ((uint8_t)ch != e.ch)) {
            continue;   /* 不匹配的通道: 消费掉(调试可接受) */
        }
        can_cmd_print_frame(&e);
        printed++;
        if ((int32_t)printed >= n) {
            break;
        }
    }
    if (printed == 0U) {
        hal_sh_print("can: no frames\r\n");
    }
}

/**
 * @brief can send <ch> <id> <dlc> <d0..dn> — 发一帧
 * @param argc 参数个数
 * @param argv 参数数组
 * @note id 与数据字节按十六进制解析(兼容 0x 前缀), 与 CAN 调试工具惯例一致; 通道号与 dlc 为十进制。
 */
static void can_cmd_send(int argc, char *argv[])
{
    uint8_t         idx;
    uint32_t        id;
    uint32_t        dlc;
    uint8_t         i;
    hal_can_frame_t f;

    if (argc < 6) {
        hal_sh_print("can send <ch> <id> <dlc> <d0..dn>  (id/data: hex)\r\n");
        return;
    }
    if (can_cmd_pick_ch(argv[2], &idx) == NULL) {
        return;
    }
    if (!sh_parse_hex(argv[3], &id) || (id > HAL_CAN_ID_MAX_EXT)) {
        hal_sh_print("can: bad id\r\n");
        return;
    }
    if (!sh_parse_u32_auto(argv[4], &dlc) || (dlc > (uint32_t)HAL_CAN_MAX_DLC)) {
        hal_sh_print("can: dlc 0~8\r\n");
        return;
    }
    if ((uint32_t)(argc - 5) < dlc) {
        hal_sh_print("can: data count < dlc\r\n");
        return;
    }

    (void)memset(&f, 0, sizeof(f));
    f.id      = id;
    f.id_type = (id > HAL_CAN_ID_MAX_STD) ? HAL_CAN_ID_EXT : HAL_CAN_ID_STD;
    f.dlc     = (uint8_t)dlc;
    for (i = 0U; i < (uint8_t)dlc; i++) {
        uint32_t b;

        if (!sh_parse_hex(argv[5U + i], &b) || (b > 0xFFU)) {
            hal_sh_print("can: byte[%u] bad\r\n", (unsigned int)i);
            return;
        }
        f.data[i] = (uint8_t)b;
    }

    if (hal_can_send_ch(idx, &f) == HAL_OK) {
        hal_sh_print("can: send ch=%u id=0x%X %s dlc=%u OK\r\n",
                     (unsigned int)idx, (unsigned int)f.id,
                     (f.id_type == HAL_CAN_ID_EXT) ? "ext" : "std",
                     (unsigned int)f.dlc);
    } else {
        hal_sh_print("can: send FAIL (not started / busy)\r\n");
    }
}

/**
 * @brief can mode <ch> <start|stop> — 启停 MCU 控制器
 * @param argc 参数个数
 * @param argv 参数数组
 * @note 只动 MCU FlexCAN; 收发器模式请用 `trcv mode`。
 */
static void can_cmd_mode(int argc, char *argv[])
{
    uint8_t idx;

    if (argc < 4) {
        hal_sh_print("can mode <ch> <start|stop>\r\n");
        return;
    }
    if (can_cmd_pick_ch(argv[2], &idx) == NULL) {
        return;
    }
    if (strcmp(argv[3], "start") == 0) {
        hal_sh_print("can: ch=%u start %s\r\n", (unsigned int)idx,
                     (hal_can_start_ch(idx) == HAL_OK) ? "OK" : "FAIL");
    } else if (strcmp(argv[3], "stop") == 0) {
        hal_sh_print("can: ch=%u stop %s\r\n", (unsigned int)idx,
                     (hal_can_stop_ch(idx) == HAL_OK) ? "OK" : "FAIL");
    } else {
        hal_sh_print("can: start|stop\r\n");
    }
}

/**
 * @brief 通道级软复位（模块 APCC 复位 + 回到未初始化态）
 * @param [in] argc 参数个数（需 3：can reset <ch>）
 * @param [in] argv 参数数组（argv[2] = 通道号）
 */
static void can_cmd_reset(int argc, char *argv[])
{
    uint8_t idx;
    hal_status_t rc;
    hal_can_t *bus;

    if (argc < 3) {
        hal_sh_print("can reset <ch>   (模块级软复位: 清 TEC/REC, 回到已初始化未启动态)\r\n");
        return;
    }
    bus = can_cmd_pick_ch(argv[2], &idx);
    if (bus == NULL) {
        return;
    }
    rc = hal_can_soft_reset_ch(idx);
    if (rc != HAL_OK) {
        hal_sh_print("can: ch=%u soft_reset FAIL (%d)\r\n", (unsigned int)idx, (int)rc);
        return;
    }
    /* 复位后 initialized=0，重新 init 才能再 start；init 不清 rx_cb（订阅保持， */
    rc = hal_can_init(bus);
    hal_sh_print("can: ch=%u reset %s (init %s)\r\n", (unsigned int)idx, "OK",
                 (rc == HAL_OK) ? "OK" : "FAIL");
}

/**
 * @brief 按实例分发到 MCAL 的平台调试访问器
 * @param [in] inst 实例号(0/1/2)
 * @retval HAL_OK 成功
 * @retval HAL_ERR_PARAM 实例号越界
 */
static hal_status_t can_dbg_of(uint8_t inst, hal_can_cvm014x_dbg_t *out)
{
    hal_status_t rc;

    switch (inst) {
#if defined(CONFIG_CAN_0)
        case 0U:
            hal_can0_cvm014x_get_dbg(out);
            rc = HAL_OK;
            break;
#endif
#if defined(CONFIG_CAN_1)
        case 1U:
            hal_can1_cvm014x_get_dbg(out);
            rc = HAL_OK;
            break;
#endif
#if defined(CONFIG_CAN_2)
        case 2U:
            hal_can2_cvm014x_get_dbg(out);
            rc = HAL_OK;
            break;
#endif
        default:
            rc = HAL_ERR_PARAM;     /* 实例未启用 / 越界 */
            break;
    }
    return rc;
}

/**
 * @brief can diag <ch> — 详细诊断
 * @param argc 参数个数
 * @param argv 参数数组
 */
static void can_cmd_diag(int argc, char *argv[])
{
    uint8_t                idx;
    hal_can_t             *bus;
    hal_can_diag_t         d;
    hal_can_cvm014x_dbg_t  dbg;

    if (argc < 3) {
        hal_sh_print("can diag <ch>\r\n");
        return;
    }
    bus = can_cmd_pick_ch(argv[2], &idx);
    if (bus == NULL) {
        return;
    }
    if (can_dbg_of(idx, &dbg) != HAL_OK) {
        return;
    }
    hal_can_get_diag(bus, &d);
    hal_sh_print("can diag[%u] %s:\r\n", (unsigned int)idx, hal_can_get_ch_name(idx));
    hal_sh_print("  init=%u run=%u\r\n",
                 (unsigned int)bus->initialized, (unsigned int)bus->started);

    if (bus->initialized != 0U) {
        hal_sh_print("  err_state=%u (0=ACTIVE 1=PASSIVE 2=BUSOFF)\r\n",
                     (unsigned int)hal_can_get_error_state(bus));
    }
    hal_sh_print("  rx=%u tx=%u tx_done=%u tx_to=%u drop=%u tx_busy=%u err=%u busoff=%u\r\n",
                 (unsigned int)d.rx_count, (unsigned int)d.tx_count,
                 (unsigned int)d.tx_done_count, (unsigned int)d.tx_timeout_count,
                 (unsigned int)d.rx_drop_count, (unsigned int)d.tx_busy_count,
                 (unsigned int)d.error_count, (unsigned int)d.busoff_count);

    hal_sh_print("  rx_nocb=%u tx_cancel=%u\r\n",
                 (unsigned int)d.rx_drop_nocb_count,
                 (unsigned int)d.tx_cancel_count);
    hal_sh_print("  last_err=%d err_event=%u err_status=0x%X\r\n",
                 (int)d.last_error, (unsigned int)d.last_error_event,
                 (unsigned int)dbg.err_status);
    if (dbg.hist.valid != 0U) {
        hal_sh_print("  snap: MCR=0x%08X CTRL1=0x%08X ECR=0x%08X ESR1=0x%08X IFLAG1=0x%08X\r\n",
                     (unsigned int)dbg.hist.mcr, (unsigned int)dbg.hist.ctrl1,
                     (unsigned int)dbg.hist.ecr, (unsigned int)dbg.hist.esr1,
                     (unsigned int)dbg.hist.iflag1);
    } else {
        hal_sh_print("  snap: none (init 未完成)\r\n");
    }
}

/**
 * @brief can reg <ch> — 关键寄存器实时值 + 位域分解 + 发送超时快照
 * @param argc 参数个数
 * @param argv 参数数组
 */
static void can_cmd_reg(int argc, char *argv[])
{
    uint8_t                idx;
    hal_can_t             *bus;
    hal_can_cvm014x_regs_t r;
    hal_can_diag_t         d;
    hal_can_cvm014x_dbg_t  dbg;
    const char            *flt_name;

    if (argc < 3) {
        hal_sh_print("can reg <ch>\r\n");
        return;
    }
    bus = can_cmd_pick_ch(argv[2], &idx);
    if (bus == NULL) {
        return;
    }
    if (can_dbg_of(idx, &dbg) != HAL_OK) {
        return;
    }
    r = dbg.live;   /* 平台寄存器布局（L-1 后由 MCAL 侧 `hal_can_cvm014x_dbg.h` 提供） */
    hal_can_get_diag(bus, &d);

    /* FLTCONF 语义(错误计数器状态): 0=主动错误 1=被动错误 2=总线关闭 */
    switch ((r.esr1 >> 4) & 3U) {
        case 0U:  flt_name = "ERR_ACTIVE"; break;
        case 1U:  flt_name = "ERR_PASSIVE"; break;
        case 2U:  flt_name = "BUS_OFF"; break;
        default:  flt_name = "RESERVED"; break;
    }

    hal_sh_print("can reg[%u] %s (FlexCAN%u):\r\n",
                 (unsigned int)idx, hal_can_get_ch_name(idx),
                 (unsigned int)bus->obj.instance);
    hal_sh_print(" MCR   =0x%08X  MDIS=%u FRZ=%u HALT=%u NOTRDY=%u FRZACK=%u LPMACK=%u FDEN=%u MAXMB=%u\r\n",
                 (unsigned int)r.mcr,
                 (unsigned int)((r.mcr >> 31U) & 1U),
                 (unsigned int)((r.mcr >> 30U) & 1U),
                 (unsigned int)((r.mcr >> 28U) & 1U),
                 (unsigned int)((r.mcr >> 27U) & 1U),
                 (unsigned int)((r.mcr >> 24U) & 1U),
                 (unsigned int)((r.mcr >> 20U) & 1U),
                 (unsigned int)((r.mcr >> 11U) & 1U),
                 (unsigned int)(r.mcr & 0x7FU));
    hal_sh_print(" CTRL1 =0x%08X  CLKSRC=%u ERRMSK=%u BOFFMSK=%u  (经典 CAN 位时序现役于 CBT: BTF=1 时 CTRL1 时序字段无效)\r\n",
                 (unsigned int)r.ctrl1,
                 (unsigned int)((r.ctrl1 >> 13U) & 1U),
                 (unsigned int)((r.ctrl1 >> 14U) & 1U),
                 (unsigned int)((r.ctrl1 >> 15U) & 1U));
    hal_sh_print(" ECR   =0x%08X  TEC=%u REC=%u\r\n",
                 (unsigned int)r.ecr,
                 (unsigned int)(r.ecr & 0xFFU),
                 (unsigned int)((r.ecr >> 8U) & 0xFFU));
    hal_sh_print(" ESR1  =0x%08X  SYNCH=%u IDLE=%u TX=%u RX=%u FLTCONF=%u(%s) BOFFINT=%u ERRINT=%u "
                 "BIT1ERR=%u BIT0ERR=%u ACKERR=%u CRCERR=%u FRMERR=%u STFERR=%u TXWRN=%u RXWRN=%u\r\n",
                 (unsigned int)r.esr1,
                 (unsigned int)((r.esr1 >> 18U) & 1U),
                 (unsigned int)((r.esr1 >> 7U) & 1U),
                 (unsigned int)((r.esr1 >> 6U) & 1U),
                 (unsigned int)((r.esr1 >> 3U) & 1U),
                 (unsigned int)((r.esr1 >> 4U) & 3U), flt_name,
                 (unsigned int)((r.esr1 >> 2U) & 1U),
                 (unsigned int)((r.esr1 >> 1U) & 1U),
                 (unsigned int)((r.esr1 >> 15U) & 1U),
                 (unsigned int)((r.esr1 >> 14U) & 1U),
                 (unsigned int)((r.esr1 >> 13U) & 1U),
                 (unsigned int)((r.esr1 >> 12U) & 1U),
                 (unsigned int)((r.esr1 >> 11U) & 1U),
                 (unsigned int)((r.esr1 >> 10U) & 1U),
                 (unsigned int)((r.esr1 >> 9U) & 1U),
                 (unsigned int)((r.esr1 >> 8U) & 1U));
    {
        /* CBT 位域(手册 45.8.19): BTF(31)/EPRESDIV(30:21)/ERJW(20:16)/ */
        uint32_t epresdiv = (r.cbt >> 21U) & 0x3FFU;
        uint32_t erjw     = (r.cbt >> 16U) & 0x1FU;
        uint32_t epropseg = (r.cbt >> 10U) & 0x3FU;
        uint32_t epseg1   = (r.cbt >> 5U) & 0x1FU;
        uint32_t epseg2   = r.cbt & 0x1FU;
        uint32_t num_tq   = 1U + (epropseg + 1U) + (epseg1 + 1U) + (epseg2 + 1U);
        uint32_t samp_ppt = ((1U + (epropseg + 1U) + (epseg1 + 1U)) * 100U) / num_tq;

        hal_sh_print(" CBT   =0x%08X  BTF=%u EPRESDIV=%u ERJW=%u EPROPSEG=%u EPSEG1=%u EPSEG2=%u"
                     "  (位时序: %uTq, 采样点 %u%%, 波特率=PEclk/(%u*%u))\r\n",
                     (unsigned int)r.cbt,
                     (unsigned int)((r.cbt >> 31U) & 1U),
                     (unsigned int)epresdiv, (unsigned int)erjw,
                     (unsigned int)epropseg, (unsigned int)epseg1, (unsigned int)epseg2,
                     (unsigned int)num_tq, (unsigned int)samp_ppt,
                     (unsigned int)(epresdiv + 1U), (unsigned int)num_tq);
    }
    hal_sh_print(" IFLAG1=0x%08X  IFLAG2=0x%08X (MB32~63 完成标志, TXMB34~37 在此)\r\n"
                 " IMASK1=0x%08X  RXMGMASK=0x%08X\r\n",
                 (unsigned int)r.iflag1, (unsigned int)r.iflag2,
                 (unsigned int)r.imask1,
                 (unsigned int)r.rxmgmask);

    {
        static const char *const code_name[16] = {
            "INACTIVE", "?1", "?2", "?3", "RX_READY", "?5", "?6", "?7",
            "TX_INACTIVE", "ABORT", "?A", "?B", "TX_REQUEST", "?D", "?E", "?F"
        };
        uint8_t k;

        for (k = 0U; k < 2U; k++) {
            uint32_t cs = r.tx_cs[k];

            hal_sh_print(" TXMB%u CS=0x%08X (CODE=%X %s DLC=%u IDE=%u RTR=%u) ID=0x%08X\r\n",
                         (unsigned int)r.tx_mbno[k], (unsigned int)cs,
                         (unsigned int)((cs >> 24U) & 0xFU),
                         code_name[(cs >> 24U) & 0xFU],
                         (unsigned int)((cs >> 16U) & 0xFU),
                         (unsigned int)((cs >> 21U) & 1U),
                         (unsigned int)((cs >> 20U) & 1U),
                         (unsigned int)r.tx_id[k]);
        }
    }

    /* 快照段: init 尾抓一次(验证配置落位), send 超时再抓(覆盖为失败现场) */
    if (dbg.hist.valid != 0U) {
        hal_sh_print(" snap   (init/tx-timeout):\r\n");
        hal_sh_print("   MCR   =0x%08X  CTRL1=0x%08X  CLKSRC=%u\r\n",
                     (unsigned int)dbg.hist.mcr, (unsigned int)dbg.hist.ctrl1,
                     (unsigned int)((dbg.hist.ctrl1 >> 13U) & 1U));
        hal_sh_print("   ECR   =0x%08X (TEC=%u REC=%u)  ESR1=0x%08X (FLTCONF=%u)  IFLAG1=0x%08X\r\n",
                     (unsigned int)dbg.hist.ecr,
                     (unsigned int)(dbg.hist.ecr & 0xFFU),
                     (unsigned int)((dbg.hist.ecr >> 8U) & 0xFFU),
                     (unsigned int)dbg.hist.esr1,
                     (unsigned int)((dbg.hist.esr1 >> 4U) & 3U),
                     (unsigned int)dbg.hist.iflag1);
    } else {
        hal_sh_print(" snap: none (init 未完成)\r\n");
    }
}

/**
 * @brief can 主命令分发
 * @param argc 参数个数(含命令名)
 * @param argv 参数数组
 * @return 恒 0
 */
static int cmd_can(int argc, char *argv[])
{
    if (argc < 2) {
        hal_sh_print("can list | send <ch> <id> <dlc> <d0..> | recv [ch] [n] | "
                     "mode <ch> <start|stop> | reset <ch> | diag <ch> | reg <ch>"
                     "  (send id/data: hex)\r\n");
        return 0;
    }
    if (strcmp(argv[1], "list") == 0) {
        can_cmd_list();
    } else if (strcmp(argv[1], "recv") == 0) {
        can_cmd_recv(argc, argv);
    } else if (strcmp(argv[1], "send") == 0) {
        can_cmd_send(argc, argv);
    } else if (strcmp(argv[1], "mode") == 0) {
        can_cmd_mode(argc, argv);
    } else if (strcmp(argv[1], "reset") == 0) {
        can_cmd_reset(argc, argv);
    } else if (strcmp(argv[1], "diag") == 0) {
        can_cmd_diag(argc, argv);
    } else if (strcmp(argv[1], "reg") == 0) {
        can_cmd_reg(argc, argv);
    } else {
        hal_sh_print("can: unknown '%s'\r\n", argv[1]);
    }
    return 0;
}

HAL_SH_EXPORT_CMD(can, cmd_can, "can -- list|send|recv|mode|reset|diag|reg (MCU FlexCAN)");
