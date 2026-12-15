/**
 * @file    nvm_cmd.c
 * @brief   nvm 中间件调试 shell 命令(`nvm`)
 *
 * @details bring-up 诊断入口: 直接读 nvm 运行时对象与块表, 并提供异步动作
 *          触发(ReadAll/EraseAll/Write)。命令经 hal_sh 段注册机制自动挂载。
 *
 * 命令一览:
 * @code
 *   nvm                  nvm 状态总览(状态机/队列深度)
 *   nvm blk              逻辑块全览(块号/尺寸/dataset 数/各 dataset 状态)
 *   nvm read  <hexId>    回显该块 dataset0 的 RAM 缓冲(ReadAll 装载结果)
 *   nvm set <hexId> <v>  用指定字节填充 dataset0 的业务数据
 *   nvm write <hexId>    把该块 dataset0 RAM 内容写回 flash(异步)
 *   nvm readall          重新触发全块读(异步)
 *   nvm eraseall         触发全擦(异步, 危险: 清空两 bank)
 * @endcode
 *
 * 异步说明: readall/eraseall/write 仅入队, 由主循环 Nvm_MainFunction 推进;
 * 执行结果用 `nvm blk` 观察(状态由 PENDING → OK/EMPTY)。
 *
 * 排查指引:
 * - nvm 状态长期 IDLE 且 queue index=0 → fee 未回报 IDLE, 查 `fee` 命令
 * - blk 全 UNINT **且 readall job≠FINISH** → ReadAll 从未推进(看 `nvm` 的 readall 行)
 * - blk 全 UNINT **且 readall job=FINISH** → **空片, 属正常**: fee 找不到块时回
 *   BL_INVALID, NvM 按 NVM_REQ_UNINT 记(见 nvm_statemachine.c 的 WMF 分支);
 *   写过一次就会变 OK。**不要**据此判定"ReadAll 没跑" —— 2026-11-03 排查时
 *   这条注释本身误导了一轮, 真正的判据是 readall 行的 job 值。
 * - blk 全 EMPTY(NOT_OK) → 块往返校验失败(CRC/读回不一致), 不是"空片"
 */

#include <stddef.h>
#include <string.h>

#include "nvm.h"
#include "nvm_cfg.h"
#include "nvm_block.h"
#include "fee.h"
#include "fee_cfg.h"
#include "nvm_layout.h"
#include "sh.h"

/** read 命令单次最大显示长度(字节), 防止刷屏 */
#define NVM_CMD_READ_MAX    (64U)

/* ================================================================
 * 内部辅助
 * ================================================================ */

/**
 * @brief 解析无符号整数(支持 0x 十六进制与十进制, 手写防溢出)
 *
 * @param[in]  s   数字串(不允许 NULL)
 * @param[out] val 解析结果
 * @return true 解析成功; false 格式错/溢出/空串
 * @note 不用 strtoul: 溢出会走 __rt_raise → _sys_exit 挂死 shell(踩坑记录)
 */
static bool parse_u32(const char *s, uint32_t *val)
{
    uint32_t v      = 0U;
    uint32_t digits = 0U;
    bool     hex    = false;

    if ((s == NULL) || (val == NULL) || (*s == '\0')) {
        return false;
    }

    if ((s[0] == '0') && ((s[1] == 'x') || (s[1] == 'X'))) {
        hex = true;
        s += 2;
        if (*s == '\0') {
            return false;
        }
    }

    while (*s != '\0') {
        uint32_t d;

        if ((*s >= '0') && (*s <= '9')) {
            d = (uint32_t)(*s - '0');
        } else if (hex && (*s >= 'a') && (*s <= 'f')) {
            d = (uint32_t)(*s - 'a') + 10U;
        } else if (hex && (*s >= 'A') && (*s <= 'F')) {
            d = (uint32_t)(*s - 'A') + 10U;
        } else {
            return false;
        }

        digits++;
        if (digits > 8U) {   /* 32 位上限 8 个数字, 超出必溢出 */
            return false;
        }
        v = (v * ((hex == true) ? 16U : 10U)) + d;
        s++;
    }

    if (digits == 0U) {
        return false;
    }
    *val = v;
    return true;
}

/**
 * @brief nvm 状态机状态转字符串
 *
 * @param s 状态机状态
 * @return 状态名(未知返回 " ?")
 */
static const char *nvm_state_str(Nvm_stateType s)
{
    switch (s) {
        case NVM_STATE_UNINIT:   return "UNINIT";
        case NVM_STATE_IDLE:     return "IDLE";
        case NVM_STATE_READ:     return "READ";
        case NVM_STATE_WRITE:    return "WRITE";
        case NVM_STATE_READALL:  return "READALL";
        case NVM_STATE_WRITEALL: return "WRITEALL";
        case NVM_STATE_ERASE:    return "ERASE";
        case NVM_STATE_ERASEALL: return "ERASEALL";
        default:                 return "INVALID";
    }
}

/**
 * @brief nvm 块状态转字符串
 *
 * @param st 块状态
 * @return 状态名(未知返回 " ?")
 */
static const char *nvm_blkstate_str(Nvm_BlockState st)
{
    switch (st) {
        case NVM_REQ_UNINT:            return "UNINT";
        case NVM_REQ_PENDING:          return "PEND";
        case NVM_REQ_ERASE:            return "ERASE";
        case NVM_REQ_NOT_OK:           return "EMPTY";
        case NVM_REQ_INTEGRITY_FAILED: return "CRC!";
        case NVM_REQ_OK:               return "OK";
        case NVM_REQ_ERROR:            return "ERROR";
        default:                       return " ?";
    }
}

/**
 * @brief 按块 id 搜块表索引
 *
 * @param id 块 id(如 NVM_BLOCK_ODO_DATASET0)
 * @param[out] blockIdx 块表索引
 * @return true 找到; false 块号不在表中
 */
static bool nvm_cmd_find_block(uint32_t id, uint16_t *blockIdx)
{
    uint16_t base;
    uint16_t idx;

    base = (uint16_t)(id & 0xFFF0U);                    /* 高 12 位=块基号 */
    idx  = Nvm_Block_Search(nvm.blockTable, base);
    if (idx == NVM_BLOCK_INVALID_IDX) {
        return false;
    }
    *blockIdx = idx;
    return true;
}

/* ================================================================
 * 子命令
 * ================================================================ */

/**
 * @brief nvm 状态总览子命令
 */
static void nvm_cmd_info(void)
{
    hal_sh_print("nvm: state=%s next=%s queue=%u/%u\r\n",
                 nvm_state_str(nvm.runtime->state),
                 nvm_state_str(nvm.runtime->nextState),
                 (unsigned int)nvm.runtime->queue->index,
                 (unsigned int)nvm.runtime->queue->memberNum);
    /* ReadAll 作业的内部进度：result=PENDING 说明只入队没执行；
     * job 停在某个步进上则说明执行到一半没人再推。排查"全 UNINT"时先看这一行。 */
    hal_sh_print("     readall: result=%u job=%u blk=%u ds=%u failed=%u\r\n",
                 (unsigned int)nvm.runtime->readAllJob->result,
                 (unsigned int)nvm.runtime->readAllJob->job,
                 (unsigned int)nvm.runtime->readAllJob->blockIdx,
                 (unsigned int)nvm.runtime->readAllJob->datasetIdx,
                 (unsigned int)nvm.runtime->readAllJob->failed);
}

/**
 * @brief 逻辑块全览子命令
 */
static void nvm_cmd_blk(void)
{
    uint16_t i;

    hal_sh_print("nvm blk table (%u blocks):\r\n"
                 "  idx  number   size type ds prio  state\r\n",
                 (unsigned int)nvm.blockTable->itemsNum);
    for (i = 0U; i < nvm.blockTable->itemsNum; i++) {
        const Nvm_BlockItemType *item = &nvm.blockTable->items[i];
        uint8_t                  ds;

        hal_sh_print("  %3u  0x%04X  %5u  %3u  %u  %3u  ",
                     (unsigned int)i,
                     (unsigned int)item->number,
                     (unsigned int)item->dataSize,
                     (unsigned int)item->type,
                     (unsigned int)item->datasetNum,
                     (unsigned int)item->priority);
        for (ds = 0U; ds < item->datasetNum; ds++) {
            hal_sh_print("%s[%s]",
                         (ds > 0U) ? " " : "",
                         nvm_blkstate_str(item->info[ds].state));
        }
        hal_sh_print("\r\n");
    }
}

/** @brief 修复原因转为稳定的 shell 文本。 */
static const char *NvmCmd_RepairReason(Nvm_RepairReasonType reason)
{
    switch(reason)
    {
        case NVM_REPAIR_NONE:           return "none";
        case NVM_REPAIR_REDUNDANT_COPY: return "redundant-copy";
        case NVM_REPAIR_CRC_DEFAULT:    return "crc-default";
        case NVM_REPAIR_EMPTY_DEFAULT:  return "empty-default";
        case NVM_REPAIR_WRITE_REJECTED: return "write-rejected";
        default:                        return "invalid";
    }
}

/** @brief 打印数据修复与布局迁移统计。 */
static void NvmCmd_Repair(void)
{
    uint32_t layoutMismatchCount = Fee_GetLayoutMismatchCount(&fee);
    uint8_t diskVersion = Fee_GetDetectedLayoutVersion(&fee);

    hal_sh_print("nvm repair: count=%u reason=%s layout=v%u disk=v%u mismatch=%u action=%s\r\n",
                 (unsigned int)Nvm_Block_GetRepairCount(),
                 NvmCmd_RepairReason(Nvm_Block_GetLastRepairReason()),
                 (unsigned int)NVM_LAYOUT_VERSION,
                 (unsigned int)diskVersion,
                 (unsigned int)layoutMismatchCount,
                 (layoutMismatchCount > 0U) ? "erase" : "ok");
}

/**
 * @brief 读块 RAM 缓冲子命令(回显 ReadAll 装载结果)
 *
 * @param id 块 id
 */
static void nvm_cmd_read(uint32_t id)
{
    uint16_t      blockIdx;
    const uint8_t *ram;
    uint16_t      size;
    uint32_t      i;

    if (!nvm_cmd_find_block(id, &blockIdx)) {
        hal_sh_print("nvm: block 0x%04X not in table\r\n", (unsigned int)id);
        return;
    }

    size = nvm.blockTable->items[blockIdx].dataSize;
    if (size > NVM_CMD_READ_MAX) {
        size = NVM_CMD_READ_MAX;
    }
    ram = NVM_BLOCK_GET_RAM_BUFF_PTR(nvm.blockTable, blockIdx, 0U);

    hal_sh_print("nvm blk 0x%04X state=%s ram[%u]:\r\n",
                 (unsigned int)id,
                 nvm_blkstate_str(nvm.blockTable->items[blockIdx].info[0U].state),
                 (unsigned int)size);
    for (i = 0U; i < size; i++) {
        hal_sh_print("%02X ", ram[i]);
        if ((i % 16U) == 15U) {
            hal_sh_print("\r\n");
        }
    }
    hal_sh_print("\r\n");
}

/**
 * @brief  用指定字节填充块的 dataset0 业务数据。
 * @param  block_id NVM 块号。
 * @param  fill_value 业务数据填充值，允许范围为 0 至 255。
 * @return 填充成功返回 true，块号或填充值无效时返回 false。
 */
static bool NvmCmd_Set(uint32_t block_id, uint32_t fill_value)
{
    uint16_t block_index;
    uint8_t *ram_buffer;
    uint16_t data_size_bytes;

    if((fill_value > UINT8_MAX) || (!nvm_cmd_find_block(block_id, &block_index)))
    {
        return false;
    }

    ram_buffer = NVM_BLOCK_GET_RAM_BUFF_PTR(nvm.blockTable, block_index, 0U);
    data_size_bytes = nvm.blockTable->items[block_index].dataSize;
    (void)memset(ram_buffer, (int32_t)fill_value, data_size_bytes);
    hal_sh_print("nvm: set 0x%04X dataset0 to 0x%02X (%u byte)\r\n",
                 (unsigned int)block_id,
                 (unsigned int)fill_value,
                 (unsigned int)data_size_bytes);
    return true;
}

/**
 * @brief 写块子命令(把 dataset0 RAM 内容写回 flash, 异步)
 *
 * @param id 块 id
 */
static void nvm_cmd_write(uint32_t id)
{
    uint16_t blockIdx;
    uint8_t  *ram;

    if (!nvm_cmd_find_block(id, &blockIdx)) {
        hal_sh_print("nvm: block 0x%04X not in table\r\n", (unsigned int)id);
        return;
    }

    ram = NVM_BLOCK_GET_RAM_BUFF_PTR(nvm.blockTable, blockIdx, 0U);
    if (Nvm_Write(&nvm, (uint16_t)id, ram) != NVM_RETURN_OK) {
        hal_sh_print("nvm: write 0x%04X rejected(state=%s)\r\n",
                     (unsigned int)id, nvm_state_str(nvm.runtime->state));
    } else {
        hal_sh_print("nvm: write 0x%04X queued(%u byte), poll `nvm blk`\r\n",
                     (unsigned int)id,
                     (unsigned int)nvm.blockTable->items[blockIdx].dataSize);
    }
}

/* ================================================================
 * 主命令分发
 * ================================================================ */

/**
 * @brief nvm 主命令入口
 *
 * @param[in] argc 参数个数(含命令名)
 * @param[in] argv 参数表
 * @return 0
 */
static int nvm_cmd(int argc, char *argv[])
{
    uint32_t id;
    uint32_t fill_value;

    if ((argc < 2) || (argv[1][0] == 'i')) {          /* nvm / nvm info */
        nvm_cmd_info();
        return 0;
    }
    if (argv[1][0] == 'b') {                          /* nvm blk */
        nvm_cmd_blk();
        return 0;
    }
    if (strcmp(argv[1], "fail") == 0) {
        if ((argc >= 3) && (strcmp(argv[2], "on") == 0)) {
            Nvm_SetWriteFailInjection(true);
        } else if ((argc >= 3) && (strcmp(argv[2], "off") == 0)) {
            Nvm_SetWriteFailInjection(false);
        }
        hal_sh_print("nvm fail: %s\r\n", Nvm_IsWriteFailInjectionEnabled() ? "on" : "off");
        return 0;
    }
    if ((argv[1][0] == 'r') && (argc >= 3) &&         /* nvm read <id> */
        parse_u32(argv[2], &id)) {
        nvm_cmd_read(id);
        return 0;
    }
    if ((argv[1][0] == 'w') && (argc >= 3) &&         /* nvm write <id> */
        parse_u32(argv[2], &id)) {
        nvm_cmd_write(id);
        return 0;
    }
    if((strcmp(argv[1], "set") == 0) && (argc >= 4) &&
       parse_u32(argv[2], &id) && parse_u32(argv[3], &fill_value))
    {
        if(!NvmCmd_Set(id, fill_value))
        {
            hal_sh_print("nvm: set 参数无效\r\n");
        }
        return 0;
    }
    if (strcmp(argv[1], "readall") == 0) {            /* nvm readall */
        if (Nvm_ReadAll(&nvm) != NVM_RETURN_OK) {
            hal_sh_print("nvm: readall rejected(state=%s)\r\n",
                         nvm_state_str(nvm.runtime->state));
        } else {
            hal_sh_print("nvm: readall queued, poll `nvm blk`\r\n");
        }
        return 0;
    }
    if (strcmp(argv[1], "eraseall") == 0) {           /* nvm eraseall(危险) */
        if (Nvm_EraseAll(&nvm) != NVM_RETURN_OK) {
            hal_sh_print("nvm: eraseall rejected(state=%s)\r\n",
                         nvm_state_str(nvm.runtime->state));
        } else {
            hal_sh_print("nvm: ERASEALL queued (两 bank 将被清空), poll `nvm blk`\r\n");
        }
        return 0;
    }
    if (strcmp(argv[1], "repair") == 0) {
        NvmCmd_Repair();
        return 0;
    }

    hal_sh_print("用法:\r\n"
                 "  nvm                状态总览(state/queue)\r\n"
                 "  nvm blk            逻辑块状态全览\r\n"
                 "  nvm read  <hexId>  回显 dataset0 RAM 内容\r\n"
                 "  nvm set <id> <v>   用字节值填充 dataset0 业务数据\r\n"
                 "  nvm write <hexId>  RAM 内容写回 flash(异步)\r\n"
                 "  nvm readall        重新全块读(异步)\r\n"
                 "  nvm repair         修复计数与布局迁移动作\r\n"
                 "  nvm fail on|off    台架单块写故障注入\r\n"
                 "  nvm eraseall       全擦两 bank(异步, 慎用)\r\n");
    return 0;
}

/* 注册到 shell(段注册机制, 自动挂载) */
HAL_SH_EXPORT_CMD(nvm, nvm_cmd,
                  "nvm: info | blk | repair | fail | read/set/write <id> | readall | eraseall");
