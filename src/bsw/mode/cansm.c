/**
 * @file    cansm.c
 * @brief   CAN 总线状态管理：通信模式请求、Bus-Off 退避与恢复决策。
 * @details 实现约定见 @ref cansm.h。本文件只做三件事：把模式请求翻译成
 *          HAL 的 start/stop、对 Bus-Off 做退避与兜底重启、把实际可用性
 *          上报给 ComM。**不持有任何其它模块的状态**。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|T18 首版：模式请求 + Bus-Off 退避/兜底重启 + 实际可用性上报|
 *
 * @author  binbina
 * @version 1.0.0
 */

#include "cansm.h"

#include <string.h>

/** @brief 控制器错误态，数值与 `hal_can_error_state_t` 一致。 */
enum
{
    CANSM_ERR_ACTIVE = 0,   /**< 错误主动，正常。 */
    CANSM_ERR_PASSIVE = 1,  /**< 错误被动，仍可通信但已降级。 */
    CANSM_ERR_BUSOFF = 2,   /**< 总线关闭，已脱离总线。 */
    CANSM_ERR_UNREADABLE = 255 /**< 读不到错误态；**不得**据此假定总线健康。 */
};

/** @brief 单网络的运行时与配置。 */
typedef struct
{
    CanSm_Status status; /**< 对外只读快照。 */
    CanSm_Config cfg;    /**< 静态配置。 */
} CanSm_Net;

static CanSm_Net nets[MODE_NET_COUNT]; /**< 两网独立，互不借用对方的退避与计数。 */
static CanSm_Ports ports;              /**< 板级接缝。 */
static bool initialized;               /**< 装配结果。 */

/**
 * @brief 计算本次软重启应使用的退避时长（指数增长并封顶）。
 * @param[in] n 网络运行时。
 * @return 退避毫秒数，不超过 @c backoff_max_ms。
 */
static uint32_t cansm_backoff(const CanSm_Net *n)
{
    uint32_t b = n->cfg.backoff_ms;
    uint8_t i;

    for (i = 0U; i < n->status.restarts; i++)
    {
        /* 先判断再翻倍，避免 32 位左移溢出后再截断成小值。 */
        if (b >= (n->cfg.backoff_max_ms / 2U))
        {
            return n->cfg.backoff_max_ms;
        }
        b <<= 1;
    }
    return (b > n->cfg.backoff_max_ms) ? n->cfg.backoff_max_ms : b;
}

/**
 * @brief 把"控制器现在的实际模式"上报给 ComM。
 * @param[in] net    网络索引。
 * @param[in] actual 实际模式。
 * @note 用 observe 而不是 confirm：这是与请求无关的事实变更，不应命中在途事务。
 */
static void cansm_publish(uint8_t net, Mode_Level actual)
{
    CanSm_Net *n = &nets[net];

    if (n->status.actual == actual)
    {
        return;
    }
    n->status.actual = actual;
    (void)ports.observe(net, actual);
}

/**
 * @brief 处理一次处于 Bus-Off 的网络。
 * @param[in]     net       网络索引。
 * @param[in]     now_ms    当前毫秒时刻。
 * @param[in,out] restarted 本轮的软重启配额（真表示本轮已用过）。
 * @details 顺序是刻意的：**先让硬件自己恢复，软件重启只是兜底**。
 *          CVM0146 的 BOFFREC=0，控制器通常能自行回到 error-active；
 *          一进 Bus-Off 就重置控制器，会打断这个自恢复并放大总线扰动。
 */
static void cansm_handle_busoff(uint8_t net, uint32_t now_ms, bool *restarted)
{
    CanSm_Net *n = &nets[net];

    n->status.degraded = true;

    if (!n->status.busoff)
    {
        /* 首次观测到：开观测窗口，上报"不可用"，不退避也不重启。 */
        n->status.busoff = true;
        n->status.restarts = 0U;
        n->status.result = MODE_BUSY;
        n->status.backoff_until = now_ms + n->cfg.backoff_ms;
        cansm_publish(net, MODE_NO);
        return;
    }

    if (Mode_Due(now_ms, n->status.backoff_until) == false)
    {
        return;
    }

    if (n->status.restarts >= n->cfg.max_restarts)
    {
        /* 额度耗尽：不再重试，把失败明确交给上层，等人工或换网。 */
        n->status.result = MODE_FAILED;
        return;
    }

    if (*restarted)
    {
        /* 单轮预算：两网同时 Bus-Off 时，本轮不再叠加第二次阻塞重启。 */
        return;
    }

    (void)ports.stop(n->cfg.controller);
    if (ports.start(n->cfg.controller) != 0)
    {
        n->status.restarts = n->cfg.max_restarts;
        n->status.result = MODE_FAILED;
        n->status.backoff_until = now_ms + n->cfg.backoff_max_ms;
        *restarted = true;
        return;
    }

    /* 重启成功**不等于**总线已恢复：状态要等下一轮读到非 BUSOFF 才改。 */
    n->status.restarts++;
    n->status.result = MODE_BUSY;
    n->status.backoff_until = now_ms + cansm_backoff(n);
    *restarted = true;
}

/**
 * @brief 处理"上轮还在 Bus-Off、这轮已不是"的恢复事件。
 * @param[in] net    网络索引。
 * @param[in] state  本轮读到的错误态。
 */
static void cansm_track(uint8_t net, uint8_t state)
{
    CanSm_Net *n = &nets[net];

    if (state == CANSM_ERR_BUSOFF)
    {
        return;
    }

    if (n->status.busoff)
    {
        /* 硬件自行恢复（或上次软重启生效）。恢复只回到 target 对应的模式，
         * 因为 start/stop 的状态在这期间没有被改过。 */
        n->status.busoff = false;
        n->status.restarts = 0U;
        n->status.result = MODE_OK;
        cansm_publish(net, (n->status.target == MODE_FULL) ? MODE_FULL : MODE_NO);
    }
    n->status.degraded = (state == CANSM_ERR_PASSIVE);
}

Mode_Result CanSm_Init(const CanSm_Config cfg[MODE_NET_COUNT], const CanSm_Ports *p)
{
    uint8_t i;

    if (initialized || cfg == NULL || p == NULL || p->start == NULL || p->stop == NULL ||
        p->listen_only == NULL || p->error_state == NULL || p->confirm == NULL ||
        p->observe == NULL)
    {
        return MODE_INVALID;
    }
    for (i = 0U; i < MODE_NET_COUNT; i++)
    {
        if ((cfg[i].backoff_ms == 0U) || (cfg[i].backoff_max_ms < cfg[i].backoff_ms))
        {
            return MODE_INVALID;
        }
    }

    (void)memset(nets, 0, sizeof(nets));
    for (i = 0U; i < MODE_NET_COUNT; i++)
    {
        nets[i].cfg = cfg[i];
        nets[i].status.actual = MODE_UNKNOWN;
        nets[i].status.target = MODE_NO;
        nets[i].status.result = MODE_OK;
        nets[i].status.last_error = CANSM_ERR_UNREADABLE;
    }
    ports = *p;
    initialized = true;
    return MODE_OK;
}

Mode_Result CanSm_Request(uint8_t net, Mode_Level target, uint32_t id)
{
    CanSm_Net *n;
    Mode_Level reached;
    Mode_Result result;
    bool was_running;
    int rc = 0;

    if (!initialized || (net >= MODE_NET_COUNT))
    {
        return MODE_BUSY;
    }
    if ((unsigned)target > (unsigned)MODE_FULL)
    {
        return MODE_INVALID;
    }
    n = &nets[net];

    /* FULL 与 SILENT 都是"控制器在运行"：区别只在 LOM 位。
     * 用运行态而不是目标值判断要不要 start —— `can_start` 会清 bus-off 粘滞与
     * 中断标志，从 FULL 切 SILENT 时多调一次会抹掉诊断现场。 */
    was_running = (n->status.target == MODE_FULL) || (n->status.target == MODE_SILENT);

    if (target == MODE_NO)
    {
        /* 停之前必须先清 LOM：stop 之后 MDIS=1，CTRL1 就写不动了，下次 start
         * 会直接继承"只收不发"——板上表现为"复位后一帧都发不出去"。
         * 此刻控制器仍在运行（SILENT 是运行态），直接清位即可。 */
        if (n->status.target == MODE_SILENT)
        {
            rc = ports.listen_only(n->cfg.controller, false);
        }
        if (rc == 0)
        {
            rc = ports.stop(n->cfg.controller);
        }
    }
    else
    {
        if (!was_running)
        {
            rc = ports.start(n->cfg.controller);
        }
        if (rc == 0)
        {
            /* 写 LOM 要求控制器不在低功耗停止态，上面已保证它是运行的。 */
            rc = ports.listen_only(n->cfg.controller, (target == MODE_SILENT));
        }
    }

    if (rc == 0)
    {
        reached = target;
        result = MODE_OK;
    }
    else
    {
        /* 任一步失败 ⇒ 控制器究竟停在什么状态不可证明，不许宣称已达目标。 */
        reached = MODE_UNKNOWN;
        result = MODE_FAILED;
    }

    n->status.actual = reached;
    n->status.result = result;
    if (result == MODE_OK)
    {
        n->status.target = target;
    }
    (void)ports.confirm(net, id, reached, result);
    return result;
}

void CanSm_MainFunction(uint32_t now_ms)
{
    uint8_t i;
    bool restarted = false;

    if (!initialized)
    {
        return;
    }

    for (i = 0U; i < MODE_NET_COUNT; i++)
    {
        CanSm_Net *n = &nets[i];
        uint8_t state = CANSM_ERR_UNREADABLE;

        if (ports.error_state(n->cfg.controller, &state) != 0)
        {
            /* 读不到就不许假定健康；也不擅自重启——重启同样读不到，只是白折腾。 */
            n->status.last_error = CANSM_ERR_UNREADABLE;
            n->status.degraded = true;
            continue;
        }
        n->status.last_error = state;

        if (state == CANSM_ERR_BUSOFF)
        {
            cansm_handle_busoff(i, now_ms, &restarted);
        }
        else
        {
            cansm_track(i, state);
        }
    }
}

const CanSm_Status *CanSm_GetStatus(uint8_t net)
{
    return (initialized && (net < MODE_NET_COUNT)) ? &nets[net].status : NULL;
}
