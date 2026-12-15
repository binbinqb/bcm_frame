/**
 * @file    fee_cmd.c
 * @brief   fee 中间件调试 shell 命令(`fee`)
 *
 * @details bring-up 诊断入口: 直接读 fee 运行时对象, 不经任何状态机推进。
 *          命令经 hal_sh 段注册机制自动挂载, 不需要手工登记。
 *
 * 命令一览:
 * @code
 *   fee            fee 状态总览(主 FSM/初始化 FSM/job 结果/活动扇区)
 *   fee sector     两个 bank 的运行时状态(标记/错误码/写指针)
 *   fee blk        fee 物理块表(块号/尺寸/最近物理地址)
 *   fee format CONFIRM  擦除全部 NvM 扇区(破坏性, 需二次确认)
 * @endcode
 *
 * 排查指引:
 * - mainFunFsm 停在 INITIALIZATION → 初始化没跑完(看 initFsm 卡在哪步)
 * - mainFunFsm = ERROR → 初始化失败, 看 sector 的 errors 位域
 * - errors 含 FORMAT_ERROR → 扇区头首字节是 0x5A(A6 判据的格式错误标记),
 *   代码**故意**不静默重初始化;确认可以丢数据后用 `fee format CONFIRM` 恢复
 * - blk 全部 phyAddr=0xFFFFFFFF → 扇区标记未建立/块头扫描没命中
 */

#include <stddef.h>
#include <string.h>

#include "fee.h"
#include "fee_cfg.h"
#include "fee_sector.h"
#include "fee_block.h"
#include "fee_jobs.h"
#include "fee_internal.h"
#include "sh.h"

/* fee_cfg.c 的运行时对象(仅供调试命令直读, 不入正式接口) */
extern const Fee_SectorType Fee_Sector;       /**< 扇区/块聚合表 */
extern Fee_RunTimeType      Fee_Runtime;      /**< fee 主运行时 */

/* ================================================================
 * 内部辅助 —— 枚举转可读字符串
 * ================================================================ */

/**
 * @brief fee 主 FSM 状态转字符串
 *
 * @param s 主 FSM 状态
 * @return 状态名(未知返回 " ?")
 */
static const char *fee_fsm_str(Fee_MainFunFsmType s)
{
    switch (s) {
        case FEE_MAIN_FUN_FSM_INITIALIZATION: return "INIT";
        case FEE_MAIN_FUN_FSM_RETRIEVAL:      return "RETRIEVAL";
        case FEE_MAIN_FUN_FSM_IDLE:           return "IDLE";
        case FEE_MAIN_FUN_FSM_READ:           return "READ";
        case FEE_MAIN_FUN_FSM_WRITE:          return "WRITE";
        case FEE_MAIN_FUN_FSM_GC:             return "GC";
        case FEE_MAIN_FUN_FSM_ERROR:          return "ERROR";
        default:                              return " ?";
    }
}

/**
 * @brief fee 初始化子 FSM 状态转字符串
 *
 * @param s 初始化子 FSM 状态
 * @return 状态名(未知返回 " ?")
 */
static const char *fee_initfsm_str(Fee_InitializationFsmType s)
{
    switch (s) {
        case FEE_INITIALIZATION_SECTOR:                        return "SECTOR";
        case FEE_INITIALIZATION_CHECK_SECTOR:                  return "CHECK_SECTOR";
        case FEE_INITIALIZATION_FIND_ACTIVE_SECTOR:            return "FIND_ACTIVE";
        case FEE_INITIALIZATION_GC_REPAIR_SECTOR:              return "GC_REPAIR";
        case FEE_INITIALIZATION_ERASE_SECTOR:                  return "ERASE_SECTOR";
        case FEE_INITIALIZATION_UNINITIALIZATION_ERASE_SECTOR: return "UNINIT_ERASE";
        case FEE_INITIALIZATION_UNINITIALIZATION:              return "UNINIT_FIRST";
        case FEE_INITIALIZATION_FINISH:                        return "FINISH";
        case FEE_INITIALIZATION_ERROR:                         return "ERROR";
        default:                                               return " ?";
    }
}

/**
 * @brief fee job 结果转字符串
 *
 * @param r job 结果
 * @return 结果名(未知返回 " ?")
 */
static const char *fee_result_str(Fee_JobResultType r)
{
    switch (r) {
        case FEE_JOB_RESULT_OK:              return "OK";
        case FEE_JOB_RESULT_NOT_OK:          return "NOT_OK";
        case FEE_JOB_RESULT_PENDING:         return "PENDING";
        case FEE_JOB_RESULT_BL_INCONSISTENT: return "BL_INCONSISTENT";
        case FEE_JOB_RESULT_BL_INVALID:      return "BL_INVALID";
        default:                             return " ?";
    }
}

/**
 * @brief fee 扇区(bank)状态转字符串
 *
 * @param s 扇区状态
 * @return 状态名(未知返回 " ?")
 */
static const char *fee_sector_str(Fee_SectorStatusType s)
{
    switch (s) {
        case FEE_SECTOR_INIT:              return "INIT";
        case FEE_SECTOR_INIT_FINISH:       return "INIT_FINISH";
        case FEE_SECTOR_START_HAND:        return "START_HAND";
        case FEE_SECTOR_START_HAND_FINISH: return "START_HAND_FINISH";
        case FEE_SECTOR_END_HAND:          return "END_HAND";
        case FEE_SECTOR_END_HAND_FINISH:   return "END_HAND_FINISH";
        case FEE_SECTOR_EN:                return "EN";
        case FEE_SECTOR_EN_FINISH:         return "EN_FINISH";
        case FEE_SECTOR_UNUSED:            return "UNUSED";
        case FEE_SECTOR_ACTIVE:            return "ACTIVE";
        case FEE_SECTOR_ERASE:             return "ERASE";
        case FEE_SECTOR_UNDEFINE:          return "UNDEFINE";
        default:                           return " ?";
    }
}

/* ================================================================
 * 子命令
 * ================================================================ */

/**
 * @brief fee 状态总览子命令
 */
static void fee_cmd_info(void)
{
    hal_sh_print("fee: fsm=%s init=%s result=%s accept=%d\r\n",
                 fee_fsm_str(Fee_Runtime.mainFunFsm),
                 fee_initfsm_str(Fee_Runtime.initializationFsm),
                 fee_result_str(Fee_Runtime.jobResult),
                 (int)Fee_Runtime.jobs->accept);

    /* 活动扇区: 初始化成功后指向 ACTIVE 的 bank, NULL=尚未找到 */
    if (Fee_Runtime.activeSector != NULL) {
        hal_sh_print("  active bank @0x%08X\r\n",
                     (unsigned int)(size_t)Fee_Runtime.activeSector->startAddr);
    } else {
        hal_sh_print("  active bank: NONE(初始化未完成或失败)\r\n");
    }
}

/**
 * @brief 扇区运行时状态子命令
 */
static void fee_cmd_sector(void)
{
    uint16_t i;

    for (i = 0U; i < Fee_Sector.sectorSize; i++) {
        const Fee_SectorConfigType *cfg = &Fee_Sector.sectors[i];

        hal_sh_print("bank %u @0x%08X: status=%s errors=0x%08X search=0x%08X\r\n",
                     (unsigned int)i,
                     (unsigned int)(size_t)cfg->startAddr,
                     fee_sector_str(cfg->info->status),
                     (unsigned int)cfg->info->errors,
                     (unsigned int)(size_t)cfg->info->searchAddr);
    }
}

/**
 * @brief fee 物理块表子命令
 */
static void fee_cmd_blk(void)
{
    uint16_t i;

    hal_sh_print("fee blk table (%u blocks):\r\n"
                 "  idx  number  size  phyAddr\r\n",
                 (unsigned int)Fee_Sector.blockSize);
    for (i = 0U; i < Fee_Sector.blockSize; i++) {
        const Fee_BlockType *blk = &Fee_Sector.blocks[i];

        hal_sh_print("  %3u  0x%04X  %4u  0x%08X\r\n",
                     (unsigned int)i,
                     (unsigned int)blk->cfg->number,
                     (unsigned int)blk->cfg->dataSize,
                     (unsigned int)(size_t)blk->info->phyAddr);
    }
}

/**
 * @brief 擦除全部 NvM 扇区, 把介质恢复到空白态
 *
 * @details **这是 A6 判据配套的人工恢复入口。** A6 规定"识别到格式错误
 *          (扇区头首字节 0x5A)时必须报格式不匹配, 不得静默重初始化"——
 *          拒绝本身是对的; 但拒绝之后若没有恢复手段, 一次失败的升级、一次
 *          负对照测试、甚至一颗来自其它项目的旧片子, 都会让设备永久卡在
 *          ERROR 且现场无法自救。本命令补上这个缺口: **由人显式确认后才擦**,
 *          而不是代码自己决定丢数据。
 *
 * @note 逐扇区擦(1 KB/次)而不是整 bank 一把擦: 中途失败能报出确切地址,
 *       而不是只得到一句"擦除失败"。
 * @note 擦完 Fee 仍停在 ERROR —— `Fee_Configure` 只在装配时跑一次。
 *       必须复位, 让它从 pristine(全空白)重新走 UNINITIALIZATION。
 * @warning 清空全部 NvM 块: 里程、防盗、VIN、DTC 快照一并丢失。
 */
static void fee_cmd_format(void)
{
    uint16_t bank;
    uint16_t done = 0U;

    hal_sh_print("format: erasing all NvM sectors (1KB each) ...\r\n");

    for (bank = 0U; bank < Fee_Sector.sectorSize; bank++) {
        const Fee_SectorConfigType *cfg = &Fee_Sector.sectors[bank];
        uint32_t k;

        for (k = 0U; k < cfg->eraseSectionNum; k++) {
            Fee_AddressType addr = (Fee_AddressType)
                (cfg->startAddr + k * (uint32_t)FEE_SECTION_LENGTH);

            if (Fee_InternalEarseCheckPhrase(addr) != FLS_STATE_OK) {
                hal_sh_print("format: FAIL at 0x%08X (erased %u so far)\r\n",
                             (unsigned int)(size_t)addr, (unsigned int)done);
                return;
            }
            done++;
        }
    }

    hal_sh_print("format: OK, %u sectors erased (all banks blank).\r\n"
                 "        复位后 Fee 从空白态重新初始化。\r\n",
                 (unsigned int)done);
}

/* ================================================================
 * 主命令分发
 * ================================================================ */

/**
 * @brief fee 主命令入口
 *
 * @param[in] argc 参数个数(含命令名)
 * @param[in] argv 参数表
 * @return 0
 */
static int fee_cmd(int argc, char *argv[])
{
    if ((argc < 2) || (argv[1][0] == 'i')) {          /* fee / fee info */
        fee_cmd_info();
        return 0;
    }
    if (argv[1][0] == 's') {                          /* fee sector */
        fee_cmd_sector();
        return 0;
    }
    if (argv[1][0] == 'b') {                          /* fee blk */
        fee_cmd_blk();
        return 0;
    }
    if (argv[1][0] == 'f') {                          /* fee format CONFIRM */
        if ((argc < 3) || (strcmp(argv[2], "CONFIRM") != 0)) {
            hal_sh_print("拒绝执行: 该命令会清空全部 NvM 数据(里程/防盗/VIN/DTC)。\r\n"
                         "  确认可以丢失后请输入: fee format CONFIRM\r\n");
            return 0;
        }
        fee_cmd_format();
        return 0;
    }

    hal_sh_print("用法:\r\n"
                 "  fee          状态总览(fsm/init/result/active bank)\r\n"
                 "  fee sector   两 bank 运行时状态与错误位\r\n"
                 "  fee blk      物理块表(phyAddr=FFFFFFFF 表示未找到)\r\n"
                 "  fee format CONFIRM\r\n"
                 "               擦除全部 NvM 扇区(破坏性, 用于格式错误后恢复)\r\n");
    return 0;
}

/* 注册到 shell(段注册机制, 自动挂载) */
HAL_SH_EXPORT_CMD(fee, fee_cmd, "fee: info | sector | blk | format CONFIRM");
