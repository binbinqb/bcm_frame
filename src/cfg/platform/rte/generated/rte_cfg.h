/**
 * @file rte_cfg.h
 * @brief RTE 端口/任务/槽/写者表（纯数据）
 *
 * @details 生成物，勿手改。由 scripts/gen_rte.py 从 sig-model.json + ports json 生成；
 *          重新生成必须逐字节一致（--check 门禁）。
 *
 * @author  binbina
 *
 * @ingroup cfg_rte
 */

#ifndef CFG_RTE_H
#define CFG_RTE_H

#include "rte.h"        /* 类型合同：Rte_PortIdType / kind / role */

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 端口数 */
#define CFG_RTE_PORT_NUM     (11U)
/** @brief 任务数 */
#define CFG_RTE_TASK_NUM     (1U)
/** @brief 快照槽数（任务 × 该任务消费的绑定） */
#define CFG_RTE_SLOT_NUM     (5U)
/** @brief TX 绑定数 */
#define CFG_RTE_TXB_NUM      (1U)
/** @brief 写者槽数（端口 × 写者） */
#define CFG_RTE_WRITER_NUM   (8U)

/** @brief 端口下标 */
#define CFG_RTE_PORT_BENCH_MODE  (0U)
#define CFG_RTE_PORT_BENCH_U16  (1U)
#define CFG_RTE_PORT_CMD_MODE  (2U)
#define CFG_RTE_PORT_CMD_SCALED  (3U)
#define CFG_RTE_PORT_LOCAL_KEY1  (4U)
#define CFG_RTE_PORT_LOCAL_KEY2  (5U)
#define CFG_RTE_PORT_LOCAL_KEY3  (6U)
#define CFG_RTE_PORT_LOCAL_POTI  (7U)
#define CFG_RTE_PORT_LOCAL_LED_R  (8U)
#define CFG_RTE_PORT_LOCAL_LED_G  (9U)
#define CFG_RTE_PORT_LOCAL_LED_B  (10U)

/** @brief 任务下标 */
#define CFG_RTE_TASK_BODY  (0U)

/** @brief TX 绑定下标（提交结果按它索引） */
#define CFG_RTE_TXB_BENCH_CMD_TX  (0U)

/* 容量契约：端口是 uint16_t，但 **T12 的 binding 仍是 uint8_t**（两个编号空间）。
 * 这里显式断言，避免「端口数够了、绑定数却悄悄截断」。 */
_Static_assert(CFG_SIG_BINDING_NUM <= 255U, "binding is uint8_t: >255 needs a new Sig contract");
_Static_assert(CFG_RTE_PORT_NUM <= 60000U, "port count exceeds practical uint16 limit");

/**
 * @brief 一个端口（生成物，const）
 * @note  `slot` 只对 RX 有意义（哪个快照槽）；`first_writer/writer_num` 只对 TX 有意义。
 * @note  表里**没有** factor/offset/choices —— 换算与枚举名一律走 `Sig_*`，
 *        避免同一事实存两份（T13 评审 P1-5）。
 */
typedef struct {
    const char *name;         /**< 端口名（诊断用） */
    uint16_t    sig_index;    /**< 语义表下标（换算/枚举名） */
    uint16_t    binding;      /**< T12 绑定下标 */
    uint16_t    slot;         /**< RX：快照槽；TX：0xFFFF */
    uint16_t    first_writer; /**< TX：写者槽起点；RX：0xFFFF */
    uint8_t     writer_num;   /**< TX：写者数 */
    uint8_t     kind;         /**< @ref rte_port_kind_t */
    uint8_t     dir;          /**< @ref rte_dir_t */
    uint8_t     layout;       /**< 布局下标（拼帧/取字段用）；IOHWAB：0xFF */
    uint8_t     backend;      /**< @ref rte_backend_kind_t：0=SIG 1=IOHWAB */
    uint16_t    task;         /**< RX：消费它的任务（读端口时校验激活任务）；TX：0xFFFF */
    uint16_t    io_id;        /**< IOHWAB：cfg_io 稳定信号 ID；SIG：0 */
} cfg_rte_port_t;

/** @brief 一个任务的任务级快照区间 */
typedef struct {
    uint16_t first_slot;      /**< 首个快照槽 */
    uint16_t slot_num;        /**< 槽数（= 该任务消费的绑定数） */
} cfg_rte_task_t;

/**
 * @brief 一个快照槽：来源 + 布局
 * @note  `backend=IOHWAB` 时 `binding` 无意义（0xFFFF），身份是 `io_id`。
 *        两类快照值分开存（网络整帧 / 本地标量），见 rte.c 的 s_local_val[]。
 */
typedef struct {
    uint16_t binding;   /**< SIG：T12 绑定；IOHWAB：0xFFFF */
    uint8_t  layout;    /**< SIG：布局；IOHWAB：0xFF */
    uint8_t  backend;   /**< @ref rte_backend_kind_t */
    uint16_t io_id;     /**< IOHWAB：cfg_io 稳定信号 ID；SIG：0 */
} cfg_rte_slot_t;

/** @brief 一个 TX 绑定的提交策略 */
typedef struct {
    uint16_t binding;
    uint8_t  layout;
    uint8_t  on_commit;       /**< 0=none 1=request */
    uint16_t first_port;      /**< 其端口区间（仅诊断） */
    uint8_t  port_num;
} cfg_rte_txb_t;

/** @brief 一个写者槽的静态配置 */
typedef struct {
    uint16_t port;
    uint8_t  role;            /**< @ref rte_writer_role_t */
    uint32_t lease_ms;        /**< 0 = 仅本任务轮次有效 */
} cfg_rte_writer_t;

/** @brief 表访问器（只读；调用方不拥有） */
const cfg_rte_port_t   *cfg_rte_ports(uint16_t *num);
const cfg_rte_task_t   *cfg_rte_tasks(uint16_t *num);
const cfg_rte_slot_t   *cfg_rte_slots(uint16_t *num);
const cfg_rte_txb_t    *cfg_rte_txb(uint16_t *num);
const cfg_rte_writer_t *cfg_rte_writers(uint16_t *num);

#ifdef __cplusplus
}
#endif

#endif /* CFG_RTE_H */
