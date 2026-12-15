/**
 * @file    uds_flash.h
 * @brief   0x34 / 0x36 / 0x37 的存储后端端口（**纯接口，不含策略**）
 *
 * @details UDS 侧只负责协议：解析地址/长度、校验块序号、维护地址递进、决定何时发 0x78。
 *          "怎么擦、怎么写、什么时候算写完"由后端回答——App 侧接 `hal_flash`，
 *          Boot 侧接自己的分区表，**同一套 UDS 代码两边都能用**。
 *
 * @section UDS_FLASH_PENDING 三个返回值就是全部协议
 *
 * | 后端返回 | UDS 侧动作 |
 * |---|---|
 * | @ref UDS_FLASH_OK | 本块完成，回正响应，块序号 +1 |
 * | @ref UDS_FLASH_PENDING | **未完成，本拍不发任何帧**，下一拍用同一份数据再调一次 |
 * | @ref UDS_FLASH_RCRRP | 未完成，且**本拍就要发一帧 `7F <sid> 78`** 告诉测试仪"还活着" |
 * | @ref UDS_FLASH_FAIL | 失败，回 NRC 0x72（通用编程失败） |
 *
 * @section UDS_FLASH_IDEMPOTENT 后端必须"同参幂等"
 *
 * 返回 @ref UDS_FLASH_PENDING 后，UDS 会用**完全相同的 (地址, 数据, 长度)** 再调一次，
 * 直到返回 OK/FAIL。所以后端必须把"进度"存在自己内部，不能靠"又调了一次"来推进语义：
 *
 * @code
 * static Uds_FlashResultType my_write(void *user, uint32_t addr, const uint8_t *data, uint16_t len)
 * {
 *     Ctx *c = user;
 *     if (c->busy_addr != addr) {       <- 换了地址就重起一次擦/写
 *         c->busy_addr = addr;
 *         c->busy_len  = len;
 *         c->step      = 0U;
 *         start_erase_or_program(addr, len);
 *     }
 *     if (!hardware_done()) {
 *         return (++c->step >= RCRRP_EVERY_N) ? UDS_FLASH_RCRRP : UDS_FLASH_PENDING;
 *     }
 *     return UDS_FLASH_OK;
 * }
 * @endcode
 *
 * `RCRRP_EVERY_N` 是**必须**的：一拍都不发会让测试仪在 P2\* 到点后放弃；
 * 每拍都发会把总线刷满 0x78。AS 的做法是"每 N 拍强制一次"，本端口沿用同一节奏。
 *
 * @note  `begin` 里可以只做边界校验（地址落在允许的分区、长度不越界），
 *        真正的擦除放 `write` 的第一拍——因为 0x34 的正响应必须在**任何破坏性动作之前**发出，
 *        否则测试仪收不到响应、不知道能不能继续，而这边已经把旧镜像擦了。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-11-03 | binbina | 首版：从 AS Dcm 的 `Dcm_ReturnWriteMemoryType` 语义抽象出四值端口 |
 *
 * @ingroup uds_ref
 */
#ifndef UDS_REF_FLASH_H
#define UDS_REF_FLASH_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 后端处理结果
 * @note  顺序不要改：0 必须是 OK，`uds_service34_37.c` 用 `>= FAIL` 判失败。
 */
typedef enum {
    UDS_FLASH_OK = 0,      /**< 本块已完成 */
    UDS_FLASH_PENDING = 1, /**< 未完成，本拍不发帧，下拍同参再调 */
    UDS_FLASH_RCRRP = 2,   /**< 未完成，本拍发 0x78 */
    UDS_FLASH_FAIL = 3     /**< 失败，回 NRC 0x72 */
} Uds_FlashResultType;

/**
 * @brief 存储后端（四个函数指针，全部可空 = 该阶段不支持）
 * @note  `abort` 可空；非空时在事务被中止（会话切换 / S3 超时 / 收到新的 0x34）时调用，
 *        用于释放"擦到一半"的状态。**不调用 abort 就重开事务**，后端会以为自己在接着擦上一块。
 */
typedef struct {
    void *user; /**< 后端私有态；四个回调第一个参数原样回传 */

    /**
     * @brief 0x34：受理下载请求
     * @param[in]  addr       请求的起始地址（已由 UDS 侧解析成大端整数）
     * @param[in]  size       请求的总长度
     * @param[out] max_block  返回本后端能接受的**最大块长**（含 SID 与块序号共 2 字节开销）
     * @return 只允许 OK / FAIL；返回 PENDING 会被当成 OK 处理（0x34 不允许挂起）
     * @note   本函数**不得做破坏性动作**（见文件头 @ref UDS_FLASH_IDEMPOTENT）
     */
    Uds_FlashResultType (*begin)(void *user, uint32_t addr, uint32_t size, uint16_t *max_block);

    /**
     * @brief 0x36：写一块
     * @param[in] addr 本块的目标地址（= 0x34 起始 + 已写偏移）
     * @param[in] data **纯数据**（不含 SID 与块序号）
     * @param[in] len  纯数据长度
     * @return 见文件头四值表；实现必须同参幂等
     */
    Uds_FlashResultType (*write)(void *user, uint32_t addr, const uint8_t *data, uint16_t len);

    /**
     * @brief 0x37：收尾（校验 / 提交 / 重算 CRC）
     * @return 同 @ref write；同样可跨拍
     * @note   这里是**唯一**允许把"下载完成"落成事实的地方。0x34/0x36 成功都只代表"数据进缓冲区"。
     */
    Uds_FlashResultType (*finish)(void *user, uint32_t addr, uint32_t size);

    /** @brief 中止事务，释放后端状态；可空。 */
    void (*abort)(void *user);
} uds_flash_t;

#ifdef __cplusplus
}
#endif
#endif /* UDS_REF_FLASH_H */
