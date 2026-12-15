/**
 * @file    uds_service34_37.c
 * @brief   0x34 RequestDownload / 0x36 TransferData / 0x37 RequestTransferExit
 *
 * @details 三个服务共用一份下载事务状态（@ref Uds_DownloadType），所以放在同一个文件里。
 *          拆成三个文件的话，任何一处改动都要在三个文件之间对齐同一套状态机，
 *          而它们本来就是**一个**流程的三段。
 *
 * @section UDS_SVC34_FLOW 事务全貌
 *
 * @code
 *   0x34  ── 解析 [地址, 长度] → flash->begin()（**只校验，不擦**）
 *          → 回 74 <len> <maxBlockLen>，state=ACTIVE，bsc=1
 *   0x36  ── 校验 bsc 连续 → flash->write(addr+offset, data, len)
 *          → OK：offset += len，bsc++（0xFF 后自然回 0x00），回 76 <bsc>
 *          → PENDING/RCRRP：**不改 offset、不改 bsc**，下拍用同一份数据再调
 *   0x37  ── flash->finish() → 回 77，state=IDLE
 * @endcode
 *
 * @section UDS_SVC34_EARLY 为什么 0x34 不许擦
 *
 * 0x34 的正响应是测试仪"可以开始发数据"的唯一凭据。若在这个函数里把旧镜像擦了，
 * 一旦响应在总线上丢了（测试仪超时重发 0x34），旧镜像已经没了、新数据还没开始传——
 * 设备变成**既不能跑旧版也没有新版**。所以破坏性动作一律推迟到 0x36 的第一拍。
 *
 * @section UDS_SVC34_RETRY 重复块的处理
 *
 * 测试仪没收到 `76 <bsc>` 时会重发同一块。此时数据**已经写过**，再写一遍是浪费，
 * 更糟的是某些 flash 后端不接受重复编程。所以：`bsc` 等于"上一块"的值时，
 * 直接回与上次相同的正响应，不重复写。
 *
 * 唯一要小心的是第一块：`bsc = 1 - 1 = 0`，而 0 是错误的块序号。所以只有
 * **已经写过至少一块**（`offset != 0`）时才把 `bsc-1` 认成重发。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-11-03 | binbina | 首版。模型取自 AS `Dcm_Dsp.c` 的下载三件套，改写为 Uds_ResultType 跨拍契约 |
 */
#include "uds_user.h"
#include <string.h>

/**
 * @brief 把大端字节串读成 32 位整数
 * @param[in] p 起始字节
 * @param[in] n 字节数，1..4
 * @return 解析结果
 * @note  独立成函数而不是内联，是为了让"4 字节且最高位为 1"这类溢出判断
 *        能在同一处做完（调用方只看 `addr_len == 4U && (p[0] & 0x80U)`）。
 */
static uint32_t uds_be_u32(const uint8_t *p, uint8_t n)
{
    uint32_t value = 0U;
    uint8_t i;

    for (i = 0U; i < n; i++) {
        value = (value << 8) | (uint32_t)p[i];
    }
    return value;
}

/**
 * @brief 0x34 请求下载
 * @param[in,out] obj 实例
 * @param[in]     msg 完整请求（`34 <dfi> <alfid> <addr...> <size...>`）
 * @param[in]     len 请求长度
 * @param[in]     op  执行阶段；**本服务不跨拍**，只用得到 INITIAL
 * @return 恒为 @ref UDS_RES_DONE
 * @retval 无（结果通过响应帧表达）
 * @note   NRC：0x24 已在下载中 / 0x22 无后端 / 0x13 长度或格式错 / 0x31 DFI≠0 或地址越界 / 0x72 后端拒绝
 */
Uds_ResultType UdsService34_RequestDownload(UdsType *obj, const uint8_t *msg, uint16_t len,
                                            Uds_OpStatusType op)
{
    uint8_t response[4];
    uint8_t size_len;
    uint8_t addr_len;
    uint32_t address;
    uint32_t size;
    uint16_t max_block = 0U;
    Uds_FlashResultType fr;

    (void)op; /* 0x34 不允许挂起：后端若返回 PENDING 会破坏"响应先于破坏性动作"的约定 */

    if (obj->download.state != UDS_DL_IDLE) {
        (void)Uds_NegativeResponse(obj, 0x34U, UDS_NRC_REQUEST_SEQUENCE_ERROR);
        return UDS_RES_DONE;
    }
    if (obj->flash == NULL) {
        (void)Uds_NegativeResponse(obj, 0x34U, UDS_NRC_CONDITIONS_NOT_CORRECT);
        return UDS_RES_DONE;
    }

    size_len = (uint8_t)((msg[2] >> 4) & 0x0FU);
    addr_len = (uint8_t)(msg[2] & 0x0FU);
    if ((size_len == 0U) || (size_len > 4U) || (addr_len == 0U) || (addr_len > 4U) ||
        (len != (uint16_t)(3U + addr_len + size_len))) {
        (void)Uds_NegativeResponse(obj, 0x34U, UDS_NRC_INCORRECT_LENGTH);
        return UDS_RES_DONE;
    }
    if (msg[1] != 0U) {
        /* dataFormatIdentifier 非 0 = 压缩或加密，本项目不支持。
         * 回 0x31 而不是 0x12：0x12 是"子功能不支持"，而 DFI 不是子功能。 */
        (void)Uds_NegativeResponse(obj, 0x34U, UDS_NRC_REQUEST_OUT_OF_RANGE);
        return UDS_RES_DONE;
    }
    if ((addr_len == 4U) && ((msg[3] & 0x80U) != 0U)) {
        /* 4 字节地址最高位为 1 ⇒ 超过 32 位寻址能力，不能截断成小地址去写 */
        (void)Uds_NegativeResponse(obj, 0x34U, UDS_NRC_REQUEST_OUT_OF_RANGE);
        return UDS_RES_DONE;
    }

    address = uds_be_u32(&msg[3], addr_len);
    size = uds_be_u32(&msg[3U + addr_len], size_len);
    if (size == 0U) {
        (void)Uds_NegativeResponse(obj, 0x34U, UDS_NRC_REQUEST_OUT_OF_RANGE);
        return UDS_RES_DONE;
    }

    fr = obj->flash->begin(obj->flash->user, address, size, &max_block);
    if (fr >= UDS_FLASH_FAIL) {
        (void)Uds_NegativeResponse(obj, 0x34U, UDS_NRC_GENERAL_PROGRAMMING_FAILURE);
        return UDS_RES_DONE;
    }
    if ((max_block == 0U) || (max_block > UDS_MAX_PAYLOAD_SIZE)) {
        max_block = UDS_MAX_PAYLOAD_SIZE;
    }

    obj->download.address = address;
    obj->download.size = size;
    obj->download.offset = 0U;
    obj->download.block_len = max_block;
    obj->download.bsc = 1U;
    obj->download.state = UDS_DL_ACTIVE;

    response[0] = 0x74U;
    response[1] = 0x20U; /* lengthFormatIdentifier：块长用 2 字节表示 */
    response[2] = (uint8_t)((max_block >> 8) & 0xFFU);
    response[3] = (uint8_t)(max_block & 0xFFU);
    (void)Uds_PositiveResponse(obj, response, 4U);
    return UDS_RES_DONE;
}

/**
 * @brief 0x36 传输数据
 * @param[in,out] obj 实例
 * @param[in]     msg 完整请求（`36 <bsc> <data...>`）
 * @param[in]     len 请求长度
 * @param[in]     op  执行阶段；**INITIAL 与 PENDING 走同一段逻辑**，因为参数完全相同、
 *                    状态只在"后端返回 OK"时才推进，重入是安全的
 * @return @ref UDS_RES_PENDING / @ref UDS_RES_RCRRP 表示本块尚未写完，其余情况返回 DONE
 * @note   NRC：0x24 未开下载 / 0x22 无后端 / 0x13 长度错 / 0x73 块序号错 / 0x72 后端失败
 */
Uds_ResultType UdsService36_TransferData(UdsType *obj, const uint8_t *msg, uint16_t len,
                                         Uds_OpStatusType op)
{
    uint8_t response[2];
    uint16_t data_len;
    uint8_t bsc;
    uint32_t remain;
    Uds_FlashResultType fr;

    (void)op; /* INITIAL / PENDING 同逻辑：进度存在 flash 后端里，本函数只按返回值推进 */

    if (obj->download.state != UDS_DL_ACTIVE) {
        (void)Uds_NegativeResponse(obj, 0x36U, UDS_NRC_REQUEST_SEQUENCE_ERROR);
        return UDS_RES_DONE;
    }
    if (obj->flash == NULL) {
        (void)Uds_NegativeResponse(obj, 0x36U, UDS_NRC_CONDITIONS_NOT_CORRECT);
        return UDS_RES_DONE;
    }
    if (len <= 2U) {
        /* 至少要有 1 字节纯数据；len 只等于 2 说明只发了 SID 与块序号 */
        (void)Uds_NegativeResponse(obj, 0x36U, UDS_NRC_INCORRECT_LENGTH);
        return UDS_RES_DONE;
    }

    bsc = msg[1];
    if ((obj->download.offset != 0U) &&
        (bsc == (uint8_t)(obj->download.bsc - 1U))) {
        /* 上一块的重发：数据已写过，回同一份响应，**不重复写** */
        response[0] = 0x76U;
        response[1] = bsc;
        (void)Uds_PositiveResponse(obj, response, 2U);
        return UDS_RES_DONE;
    }
    if (bsc != obj->download.bsc) {
        (void)Uds_NegativeResponse(obj, 0x36U, UDS_NRC_WRONG_BLOCK_SEQUENCE);
        return UDS_RES_DONE;
    }

    data_len = (uint16_t)(len - 2U);
    remain = obj->download.size - obj->download.offset;
    if (((uint32_t)data_len > remain) ||
        ((uint32_t)data_len > ((uint32_t)obj->download.block_len - 2U))) {
        (void)Uds_NegativeResponse(obj, 0x36U, UDS_NRC_INCORRECT_LENGTH);
        return UDS_RES_DONE;
    }

    fr = obj->flash->write(obj->flash->user, obj->download.address + obj->download.offset,
                           &msg[2], data_len);
    if (fr == UDS_FLASH_PENDING) {
        return UDS_RES_PENDING;
    }
    if (fr == UDS_FLASH_RCRRP) {
        return UDS_RES_RCRRP;
    }
    if (fr >= UDS_FLASH_FAIL) {
        (void)Uds_NegativeResponse(obj, 0x36U, UDS_NRC_GENERAL_PROGRAMMING_FAILURE);
        return UDS_RES_DONE;
    }

    obj->download.offset += (uint32_t)data_len;
    response[0] = 0x76U;
    response[1] = bsc;
    (void)Uds_PositiveResponse(obj, response, 2U);
    /* 块序号 0xFF 之后回 0x00（ISO 14229-1 的块序号回绕规则）；
     * uint8_t 加一自然溢出，不需要额外分支。 */
    obj->download.bsc = (uint8_t)(bsc + 1U);
    return UDS_RES_DONE;
}

/**
 * @brief 0x37 请求传输退出
 * @param[in,out] obj 实例
 * @param[in]     msg 完整请求（`37`，可带 dataRecord，本项目忽略）
 * @param[in]     len 请求长度
 * @param[in]     op  执行阶段
 * @return @ref UDS_RES_PENDING / @ref UDS_RES_RCRRP 表示后端收尾未完成，其余返回 DONE
 * @note   **这是唯一允许把"下载完成"落成事实的地方**。0x34/0x36 成功只代表数据进了缓冲区。
 * @note   NRC：0x24 未开下载 / 0x22 无后端 / 0x72 后端失败（校验不过也走这条）
 */
Uds_ResultType UdsService37_RequestTransferExit(UdsType *obj, const uint8_t *msg, uint16_t len,
                                                Uds_OpStatusType op)
{
    uint8_t response[1];
    Uds_FlashResultType fr;

    (void)op;
    (void)msg;
    (void)len; /* dataRecord 本项目不使用；长度合法已由服务表 min_len 拦住 */

    if (obj->download.state != UDS_DL_ACTIVE) {
        (void)Uds_NegativeResponse(obj, 0x37U, UDS_NRC_REQUEST_SEQUENCE_ERROR);
        return UDS_RES_DONE;
    }
    if (obj->flash == NULL) {
        (void)Uds_NegativeResponse(obj, 0x37U, UDS_NRC_CONDITIONS_NOT_CORRECT);
        return UDS_RES_DONE;
    }

    fr = obj->flash->finish(obj->flash->user, obj->download.address, obj->download.size);
    if (fr == UDS_FLASH_PENDING) {
        return UDS_RES_PENDING;
    }
    if (fr == UDS_FLASH_RCRRP) {
        return UDS_RES_RCRRP;
    }
    if (fr >= UDS_FLASH_FAIL) {
        (void)Uds_NegativeResponse(obj, 0x37U, UDS_NRC_GENERAL_PROGRAMMING_FAILURE);
        return UDS_RES_DONE;
    }

    obj->download.state = UDS_DL_IDLE;
    response[0] = 0x77U;
    (void)Uds_PositiveResponse(obj, response, 1U);
    return UDS_RES_DONE;
}
