/**
 * @file rte_cfg.c
 * @brief RTE 表定义（纯数据 + 只读访问器）
 *
 * @details 生成物，勿手改。由 scripts/gen_rte.py 从 sig-model.json + ports json 生成；
 *          重新生成必须逐字节一致（--check 门禁）。
 *
 * @author  binbina
 *
 * @ingroup cfg_rte
 */

#include "rte_cfg.h"
#include "periph/cfg_io.h"   /* CFG_IO_SIG_*：本地端口的稳定信号 ID */

/* ── 端口表 ── */
static const cfg_rte_port_t s_ports[] = {
    /* 0: bench_mode (RX, task=body slot=0) */
    { .name = "bench_mode", .sig_index = 1U, .binding = 0U, .slot = 0U,
      .first_writer = 0xFFFFU, .writer_num = 0U, .kind = 0U, .dir = 0U, .layout = 0U,
      .task = 0U, .backend = 0U, .io_id = 0U },
    /* 1: bench_u16 (RX, task=body slot=0) */
    { .name = "bench_u16", .sig_index = 2U, .binding = 0U, .slot = 0U,
      .first_writer = 0xFFFFU, .writer_num = 0U, .kind = 4U, .dir = 0U, .layout = 0U,
      .task = 0U, .backend = 0U, .io_id = 0U },
    /* 2: cmd_mode (TX, txb writers=2) */
    { .name = "cmd_mode", .sig_index = 8U, .binding = 1U, .slot = 0xFFFFU,
      .first_writer = 0U, .writer_num = 2U, .kind = 0U, .dir = 1U, .layout = 1U,
      .task = 0xFFFFU, .backend = 0U, .io_id = 0U },
    /* 3: cmd_scaled (TX, txb writers=1) */
    { .name = "cmd_scaled", .sig_index = 7U, .binding = 1U, .slot = 0xFFFFU,
      .first_writer = 2U, .writer_num = 1U, .kind = 4U, .dir = 1U, .layout = 1U,
      .task = 0xFFFFU, .backend = 0U, .io_id = 0U },
    /* 4: local_key1 (RX, task=body slot=1) */
    { .name = "local_key1", .sig_index = 65535U, .binding = 65535U, .slot = 1U,
      .first_writer = 0xFFFFU, .writer_num = 0U, .kind = 1U, .dir = 0U, .layout = 255U,
      .task = 0U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALKEY1 },
    /* 5: local_key2 (RX, task=body slot=2) */
    { .name = "local_key2", .sig_index = 65535U, .binding = 65535U, .slot = 2U,
      .first_writer = 0xFFFFU, .writer_num = 0U, .kind = 1U, .dir = 0U, .layout = 255U,
      .task = 0U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALKEY2 },
    /* 6: local_key3 (RX, task=body slot=3) */
    { .name = "local_key3", .sig_index = 65535U, .binding = 65535U, .slot = 3U,
      .first_writer = 0xFFFFU, .writer_num = 0U, .kind = 1U, .dir = 0U, .layout = 255U,
      .task = 0U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALKEY3 },
    /* 7: local_poti (RX, task=body slot=4) */
    { .name = "local_poti", .sig_index = 65535U, .binding = 65535U, .slot = 4U,
      .first_writer = 0xFFFFU, .writer_num = 0U, .kind = 4U, .dir = 0U, .layout = 255U,
      .task = 0U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALPOTI },
    /* 8: local_led_r (TX, local writers=2) */
    { .name = "local_led_r", .sig_index = 65535U, .binding = 65535U, .slot = 0xFFFFU,
      .first_writer = 3U, .writer_num = 2U, .kind = 1U, .dir = 1U, .layout = 255U,
      .task = 0xFFFFU, .backend = 1U, .io_id = CFG_IO_SIG_LOCALLEDR },
    /* 9: local_led_g (TX, local writers=2) */
    { .name = "local_led_g", .sig_index = 65535U, .binding = 65535U, .slot = 0xFFFFU,
      .first_writer = 5U, .writer_num = 2U, .kind = 1U, .dir = 1U, .layout = 255U,
      .task = 0xFFFFU, .backend = 1U, .io_id = CFG_IO_SIG_LOCALLEDG },
    /* 10: local_led_b (TX, local writers=1) */
    { .name = "local_led_b", .sig_index = 65535U, .binding = 65535U, .slot = 0xFFFFU,
      .first_writer = 7U, .writer_num = 1U, .kind = 1U, .dir = 1U, .layout = 255U,
      .task = 0xFFFFU, .backend = 1U, .io_id = CFG_IO_SIG_LOCALLEDB },
};

static const cfg_rte_task_t s_tasks[] = {
    { .first_slot = 0U, .slot_num = 5U },   /* body */
};

static const cfg_rte_slot_t s_slots[] = {
    { .binding = 0U, .layout = 0U, .backend = 0U, .io_id = 0U },   /* slot 0 */
    { .binding = 65535U, .layout = 255U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALKEY1 },   /* slot 1 */
    { .binding = 65535U, .layout = 255U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALKEY2 },   /* slot 2 */
    { .binding = 65535U, .layout = 255U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALKEY3 },   /* slot 3 */
    { .binding = 65535U, .layout = 255U, .backend = 1U, .io_id = CFG_IO_SIG_LOCALPOTI },   /* slot 4 */
};

static const cfg_rte_txb_t s_txb[] = {
    { .binding = 1U, .layout = 1U, .on_commit = 1U, .first_port = 2U, .port_num = 2U },
};

static const cfg_rte_writer_t s_writers[] = {
    { .port = 2U, .role = 0U, .lease_ms = 0U },
    { .port = 2U, .role = 1U, .lease_ms = 2000U },
    { .port = 3U, .role = 0U, .lease_ms = 0U },
    { .port = 8U, .role = 0U, .lease_ms = 0U },
    { .port = 8U, .role = 1U, .lease_ms = 2000U },
    { .port = 9U, .role = 0U, .lease_ms = 0U },
    { .port = 9U, .role = 1U, .lease_ms = 2000U },
    { .port = 10U, .role = 0U, .lease_ms = 0U },
};

const cfg_rte_port_t *cfg_rte_ports(uint16_t *num)
{
    if (num != (void *)0) {
        *num = (uint16_t)(sizeof(s_ports) / sizeof(s_ports[0]));
    }
    return s_ports;
}

const cfg_rte_task_t *cfg_rte_tasks(uint16_t *num)
{
    if (num != (void *)0) {
        *num = (uint16_t)(sizeof(s_tasks) / sizeof(s_tasks[0]));
    }
    return s_tasks;
}

const cfg_rte_slot_t *cfg_rte_slots(uint16_t *num)
{
    if (num != (void *)0) {
        *num = (uint16_t)(sizeof(s_slots) / sizeof(s_slots[0]));
    }
    return s_slots;
}

const cfg_rte_txb_t *cfg_rte_txb(uint16_t *num)
{
    if (num != (void *)0) {
        *num = (uint16_t)(sizeof(s_txb) / sizeof(s_txb[0]));
    }
    return s_txb;
}

const cfg_rte_writer_t *cfg_rte_writers(uint16_t *num)
{
    if (num != (void *)0) {
        *num = (uint16_t)(sizeof(s_writers) / sizeof(s_writers[0]));
    }
    return s_writers;
}
