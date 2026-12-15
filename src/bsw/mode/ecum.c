/**
 * @file ecum.c
 * @brief 可撤销的睡眠和关机事务
 * @details 单调毫秒时基，除显式唤醒端口外由单一调度上下文持有。
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|F2 首版|
 */
#include "ecum.h"
#include <string.h>
static EcuM_Ports io; /**< 板级及服务接缝。 */
static EcuM_Status status; /**< 单上下文状态。 */
static EcuM_Target target; /**< 待执行目标。 */
static uint32_t budget, validation, until, epoch, expires[MODE_WAKE_COUNT]; /**< 毫秒期限及唤醒代。 */
Mode_Result EcuM_Init(const EcuM_Ports *p, uint32_t prepare_ms, uint32_t validation_ms)
{
    if (p == NULL || !p->take || !p->validate || !p->prepare || !p->ready || !p->commit || !p->abort ||
        prepare_ms == 0U || validation_ms == 0U || prepare_ms > INT32_MAX || validation_ms > INT32_MAX) {
        return MODE_INVALID;
    }
    io = *p;
    budget = prepare_ms;
    validation = validation_ms;
    memset(&status, 0, sizeof(status));
    target = ECU_KEEP_RUN;
    return MODE_OK;
}
Mode_Result EcuM_Request(EcuM_Target t)
{
    if (!io.take || (unsigned)t > ECU_SHUTDOWN) {
        return MODE_INVALID;
    }
    if (status.state == ECU_OFF || status.state == ECU_SLEEPING) {
        return MODE_BUSY;
    }
    if (status.state == ECU_PREPARE && t != target && t != ECU_KEEP_RUN) {
        return MODE_BUSY;
    }
    target = t;
    return MODE_OK;
}
static void cancel(Mode_Result result)
{
    io.abort(status.transaction);
    target = ECU_KEEP_RUN;
    status.state = ECU_RUN;
    status.result = result;
}
void EcuM_MainFunction(uint32_t now_ms, bool allow_power_down)
{
    EcuM_Wake wake;
    uint8_t i;
    if (!io.take || status.state == ECU_OFF) {
        return;
    }
    wake = io.take();
    if (wake.mask != 0U) {
        uint8_t new_sources = (uint8_t)(wake.mask & (uint8_t)~status.pending);
        if (status.state == ECU_PREPARE) {
            cancel(MODE_BUSY);
        }
        target = ECU_KEEP_RUN;
        status.pending |= wake.mask;
        status.state = ECU_VALIDATING;
        status.validated &= (uint8_t)~wake.mask;
        status.expired &= (uint8_t)~wake.mask;
        for (i = 0; i < MODE_WAKE_COUNT; i++) {
            if (new_sources & (1U << i)) {
                expires[i] = now_ms + validation;
            }
        }
    }
    if (status.state == ECU_VALIDATING) {
        for (i = 0; i < MODE_WAKE_COUNT; i++) {
            uint8_t bit = (uint8_t)(1U << i);
            if (status.pending & bit) {
                Mode_Result r = Mode_Due(now_ms, expires[i]) ? MODE_TIMEOUT : io.validate(i);
                if (r != MODE_BUSY) {
                    status.pending &= (uint8_t)~bit;
                    if (r == MODE_OK) {
                        status.validated |= bit;
                    } else {
                        status.expired |= bit;
                        status.result = r;
                    }
                }
            }
        }
        if (!status.pending) {
            status.state = ECU_RUN;
        }
        return;
    }
    if (status.state == ECU_STARTUP) {
        status.state = ECU_RUN;
        return;
    }
    if (status.state == ECU_RUN && target != ECU_KEEP_RUN && allow_power_down) {
        if (++status.transaction == 0U) {
            ++status.transaction;
        }
        epoch = wake.epoch;
        until = now_ms + budget;
        status.state = ECU_PREPARE;
        status.result = io.prepare(status.transaction, target);
        if (status.result != MODE_OK) {
            cancel(status.result);
        }
        return;
    }
    if (status.state == ECU_PREPARE) {
        if (!allow_power_down || wake.epoch != epoch || target == ECU_KEEP_RUN) {
            cancel(MODE_BUSY);
            return;
        }
        if (Mode_Due(now_ms, until)) {
            cancel(MODE_TIMEOUT);
            return;
        }
        status.result = io.ready(status.transaction);
        if (status.result == MODE_BUSY) {
            return;
        }
        if (status.result != MODE_OK) {
            cancel(status.result);
            return;
        }
        status.result = io.commit(status.transaction, epoch, target);
        if (status.result != MODE_OK) {
            cancel(status.result);
            return;
        }
        status.state = target == ECU_SLEEP ? ECU_SLEEPING : ECU_OFF;
        target = ECU_KEEP_RUN;
    }
}
const EcuM_Status *EcuM_GetStatus(void)
{
    return io.take ? &status : NULL;
}
