/**
 * @file    uds_service31.c
 * @brief   0x31 RoutineControl —— Boot 专用例程表（FF00 / F001 / FF01 / FF03）。
 *
 * @details 只实现 `startRoutine`（子功能 01）。四个例程与定案 §5 的刷写时序对应：
 *
 * | RID  | 名称 | 作用 | 跨拍 |
 * |---|---|---|---|
 * | FF00 | eraseMemory        | 整槽擦除非活动槽 | **是**（每拍 4 扇区，约 80 ms） |
 * | F001 | checkIntegrity     | 头 + 全量 CRC 自检 | 否（约 4 ms） |
 * | FF01 | checkDependencies  | 依赖性检查（当前无标定依赖，恒通过） | 否 |
 * | FF03 | commit             | 校验并登记 PENDING + preferred | 否（两次 DFlash 提交） |
 *
 * @note   例程失败一律回**肯定响应 + status = 1**，不是 NRC：ISO 14229 里
 *         `routineStatusRecord` 的语义就是"例程跑了但结论是否定"，测试仪据此
 *         区分"没跑起来"（NRC）与"跑了但失败"（status≠0）。
 * @note   `FF01` 目前恒通过并在响应里带 `0x00`：标定区已挪到 DFlash（定案 §2.3），
 *         Boot 没有可比的依赖数据。等 CalStore 合同冻结后再填真实判据。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P2b 首版：四例程（擦除/自检/依赖/提交）|
 *
 * @author  binbina
 * @version 1.0.0
 */

#include "../uds_user.h"

#if defined(CONFIG_BOOTLOADER)

#include "boot_flash.h"
#include "boot_image.h"
#include "boot_state.h"

/** @brief 支持的例程号。 */
#define BOOT_RID_ERASE_MEMORY       (0xFF00U)
#define BOOT_RID_CHECK_INTEGRITY    (0xF001U)
#define BOOT_RID_CHECK_DEPENDENCY   (0xFF01U)
#define BOOT_RID_COMMIT             (0xFF03U)

/**
 * @brief  回 `71 01 <RID> <status>`。
 * @param[in] rid    例程号。
 * @param[in] status 0 = 成功；非 0 = 例程否定结论。
 */
static Uds_ResultType routine_response(UdsType *obj, uint16_t rid, uint8_t status)
{
    uint8_t rsp[5];

    rsp[0] = 0x71U;
    rsp[1] = 0x01U;
    rsp[2] = (uint8_t)(rid >> 8U);
    rsp[3] = (uint8_t)(rid & 0xFFU);
    rsp[4] = status;
    (void)Uds_PositiveResponse(obj, rsp, 5U);

    return UDS_RES_DONE;
}

Uds_ResultType UdsService31_RoutineControl(UdsType *obj, const uint8_t *msg, uint16_t len,
                                           Uds_OpStatusType op)
{
    uint16_t rid;
    Uds_FlashResultType fr;

    if (len < 4U)
    {
        (void)Uds_NegativeResponse(obj, 0x31U, UDS_NRC_INCORRECT_LENGTH);
        return UDS_RES_DONE;
    }
    if ((msg[1] & 0x7FU) != 0x01U)
    {
        /* 只支持 startRoutine；stop/requestResults 在刷写流程里没有调用者，
         * 与其实现一半，不如明确回"子功能不支持"。 */
        (void)Uds_NegativeResponse(obj, 0x31U, UDS_NRC_SUB_FUNCTION_NOT_SUPPORTED);
        return UDS_RES_DONE;
    }

    rid = (uint16_t)(((uint16_t)msg[2] << 8U) | (uint16_t)msg[3]);

    switch (rid)
    {
        case BOOT_RID_ERASE_MEMORY:
            fr = BootFlash_EraseSlotStep();
            if (fr == UDS_FLASH_PENDING)
            {
                return UDS_RES_PENDING;
            }
            if (fr == UDS_FLASH_RCRRP)
            {
                return UDS_RES_RCRRP;
            }
            return routine_response(obj, rid, (fr == UDS_FLASH_OK) ? 0U : 1U);

        case BOOT_RID_CHECK_INTEGRITY:
        {
            boot_image_info_t info;
            bool ok = boot_image_check(BootFlash_TargetBase(), 0U, &info);
            return routine_response(obj, rid, ok ? 0U : 1U);
        }

        case BOOT_RID_CHECK_DEPENDENCY:
            /* 无标定/硬件依赖数据可比（定案 §2.3：标定已移出 PFlash）。 */
            return routine_response(obj, rid, 0U);

        case BOOT_RID_COMMIT:
        {
            boot_image_info_t info;

            if (!boot_image_check(BootFlash_TargetBase(), 0U, &info))
            {
                return routine_response(obj, rid, 1U);
            }
            if (!BootState_CommitPending(BootState_Target(), info.image_size, info.image_crc))
            {
                return routine_response(obj, rid, 1U);
            }
            /* 提交后刷新 F1F0：活动槽/目标槽都变了，测试仪下一次查询要看到新值。 */
            {
                const boot_meta_t *m = BootState_Meta();
                UdsRefCfg_SetSlotInfo(BootState_Active(), BootState_Target(),
                                      m->slot[0].state, m->slot[1].state, 0U, 0U);
            }
            return routine_response(obj, rid, 0U);
        }

        default:
            (void)Uds_NegativeResponse(obj, 0x31U, UDS_NRC_REQUEST_OUT_OF_RANGE);
            return UDS_RES_DONE;
    }
}

#else /* !CONFIG_BOOTLOADER：App 侧只有"确认"这一条例程 */

#include "boot_confirm.h"

/**
 * @brief 0x31 RoutineControl（App 版）：只实现 FF02 —— 强制确认本槽。
 * @details 自动确认在 `boot_confirm.c`（跑满 5 s）；本入口给测试仪"立刻确认"
 *          的能力（台架上不想等，或产线工装要在下线前钉死状态）。
 *          其它例程一律回 NRC 0x31：App 既不擦自己的槽，也不做刷写自检。
 */
Uds_ResultType UdsService31_RoutineControl(UdsType *obj, const uint8_t *msg, uint16_t len,
                                           Uds_OpStatusType op)
{
    uint16_t rid;
    uint8_t rsp[5];

    (void)op;

    if (len < 4U)
    {
        (void)Uds_NegativeResponse(obj, 0x31U, UDS_NRC_INCORRECT_LENGTH);
        return UDS_RES_DONE;
    }
    if ((msg[1] & 0x7FU) != 0x01U)
    {
        (void)Uds_NegativeResponse(obj, 0x31U, UDS_NRC_SUB_FUNCTION_NOT_SUPPORTED);
        return UDS_RES_DONE;
    }
    rid = (uint16_t)(((uint16_t)msg[2] << 8U) | (uint16_t)msg[3]);
    if (rid != 0xFF02U)
    {
        (void)Uds_NegativeResponse(obj, 0x31U, UDS_NRC_REQUEST_OUT_OF_RANGE);
        return UDS_RES_DONE;
    }

    rsp[0] = 0x71U;
    rsp[1] = 0x01U;
    rsp[2] = (uint8_t)(rid >> 8U);
    rsp[3] = (uint8_t)(rid & 0xFFU);
    rsp[4] = BootConfirm_Force() ? 0U : 1U;    /* 1 = 本来就不是 PENDING / 写失败 */
    (void)Uds_PositiveResponse(obj, rsp, 5U);
    return UDS_RES_DONE;
}

#endif /* CONFIG_BOOTLOADER */
