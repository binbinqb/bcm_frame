/**
 * @file cantp_cap.h
 * @brief CanTp 编译容量及协议常量。
 * @details T14 V0.6 项目接口；同一通信任务串行调用，不承诺 AUTOSAR 签名兼容。
 * @author binbina
 * @version V1.1.0
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 建立单帧阶段容量合同 |
 * | V1.1.0 | 2026-11-03 | binbina | 填充字节 0xCC→0x55（Q/FT R487 §5 硬性要求） |
 */
#ifndef CANTP_CAP_H
#define CANTP_CAP_H

#ifndef CANTP_CAP_MAX_INSTANCE
/** 实例上限，产品可覆盖。 */
#define CANTP_CAP_MAX_INSTANCE (2U)
#endif

#ifndef CANTP_CAP_MAX_NSDU
/** SDU 槽上限，1..64，产品可覆盖。 */
#define CANTP_CAP_MAX_NSDU (8U)
#endif

#ifndef CANTP_CAP_MAX_TIMING
/** 时间 profile 上限，产品可覆盖。 */
#define CANTP_CAP_MAX_TIMING (2U)
#endif

/** 保留编号，不能作为有效 N-PDU。 */
#define CANTP_NPDU_NONE (0xFFFFU)

/** 协议载荷硬上限。 */
#define CANTP_MAX_SDU (4098U)

/** 普通寻址 SF 载荷上限。 */
#define CANTP_SF_MAX_NORMAL (7U)

/** 扩展寻址 SF 载荷上限。 */
#define CANTP_SF_MAX_EXT (6U)

/** 发送填充字节，不用于 RX 填充值校验。
 *  @note 取值是**规范硬性要求**，不是口味问题：Q/FT R487 §5「CAN 报文的长度 DLC
 *        应设置为 8，未使用的字节应使用 **0x55** 进行数据填充」。原来填 0xCC，
 *        与福田规范不符；对端若校验填充值会直接判该帧非法。 */
#define CANTP_PAD_BYTE (0x55U)

_Static_assert(CANTP_CAP_MAX_INSTANCE >= 1U, "instance capacity must be positive");
_Static_assert(CANTP_CAP_MAX_INSTANCE <= 65535U, "instance capacity must fit id");
_Static_assert(CANTP_CAP_MAX_NSDU >= 1U, "SDU capacity must be positive");
_Static_assert(CANTP_CAP_MAX_NSDU <= 64U, "SDU capacity must not exceed 64");
_Static_assert(CANTP_CAP_MAX_TIMING >= 1U, "timing capacity must be positive");
_Static_assert(CANTP_CAP_MAX_TIMING <= 256U, "timing index must fit uint8");
_Static_assert(CANTP_SF_MAX_EXT < CANTP_SF_MAX_NORMAL, "extended SF has address overhead");
_Static_assert(CANTP_SF_MAX_NORMAL < 8U, "SF must fit classic CAN");
_Static_assert(CANTP_MAX_SDU <= 0xFFFFU, "SDU length must fit configuration");

#endif
