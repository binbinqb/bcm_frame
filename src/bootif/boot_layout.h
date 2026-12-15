/**
 * @file    boot_layout.h
 * @brief   A/B 分区与镜像布局的唯一真源。
 *
 * @details 这份头文件是 **ICF 链接脚本、后构建打包脚本、Boot 校验逻辑、配置门禁**
 *          四方共同的地址依据。任何一方私自定义地址都会导致"能编过、能烧进去、
 *          但校验永远失败"——所以这里把全部边界写成常量 + 编译期断言，
 *          让不一致在**编译时**就报错，而不是留到台架上猜。
 *
 *          设计依据：`doc/bcm_frame/10-设计/Bootloader升级方案-定案-2026-11-03.md` §2。
 *
 * @par PFlash 分区（1 MiB，擦除单位 2 KiB，编程 phrase 8 B）
 * @code
 *   0x00000000 ┌──────────────┐
 *              │  BOOT  64 KiB│  复位入口、镜像选择、刷写
 *   0x00010000 ├──────────────┤
 *              │  APP A 480 KiB│
 *   0x00088000 ├──────────────┤
 *              │  APP B 480 KiB│
 *   0x00100000 └──────────────┘
 * @endcode
 *
 * @note    **为什么 PFlash 里不再有 CAL 区**（定案 §2.3）：标定已由 `nvm_layout.h`
 *          在 DFlash `0x09000` 起预留 90 KiB。再在 PFlash 占 64 KiB 是重复占地；
 *          更关键的是 PFlash 擦写期间同块取指停顿（手册 §32.3.3.3），标定是整车
 *          下线后还要反复调的东西，每改一个参数就把 CAN 中断推迟 20 ms 不可接受。
 *          DFlash 是独立设备，不停机。App 槽因此从 448 KiB 扩回 480 KiB。
 *
 * @note    **为什么 bank 末尾不再有版本/CRC 字段**（定案 §2.2）：版本与预期 CRC
 *          进入每槽 32 B 镜像头（见 `app_hdr.h`），Meta 只缓存验证摘要。
 *          旧的 `BOOTIF_APP_VER_OFF` / `BOOTIF_APP_CRC_OFF` 已删除。
 *
 * @note    **为什么用 `#define` 而不是 `enum`**：这些是纯地址/尺寸常量，会参与
 *          `_Static_assert` 里的算术比较。用 `enum` 时 IAR 会报
 *          `Warning[Pa089]`（枚举与其他类型混用），而本项目要求 0 warning。
 *          统一加 `UL` 后缀还顺带避免了 32 位有符号比较的隐患。
 *
 * @warning 本文件**只放地址与尺寸**，不放结构体、不放函数。Boot 与 App 都要包含它，
 *          任何一侧引入依赖都会把 Boot 的可信基撑大。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-03|binbina|T21-1 首版：四分区 + 标定双槽 + App 内偏移 + 交叉断言|
 * |1.0.1|2026-11-03|binbina|常量由 `enum` 改 `#define`：消除 IAR Pa089（枚举混算）警告|
 * |2.0.0|2026-11-03|binbina|按定案 §2 重构：CAL 移出 PFlash，App A/B 各 480 KiB（0x10000/0x88000），末尾 ver/crc 字段删除，新增镜像头偏移常量|
 * |2.1.0|2026-11-04|binbina|T21-2 修订：请求字 0x1FFFFFF0→0x2000EFF0（SRAM_U 顶），SDK 启动文件零改动（ECC 循环经 ICF 的 __RAM_END 收顶豁免），参照跑通工程 H:/frame 同址同魔数|
 *
 * @author  binbina
 * @version 2.1.0
 */

#ifndef BCM_BOOTIF_BOOT_LAYOUT_H
#define BCM_BOOTIF_BOOT_LAYOUT_H

#include <stdint.h>

#include "nvm_layout.h"   /* NVM_PARAM_SEC_*：PARAM 偏移的唯一真源，这里只做交叉校验 */

/* ================================================================
 * 1 PFlash 物理常量
 * ================================================================ */

/** @brief PFlash 基址。 */
#define BOOTIF_PFLASH_BASE   (0x00000000UL)
/** @brief PFlash 容量：1 MiB。 */
#define BOOTIF_PFLASH_SIZE   (0x00100000UL)
/** @brief 擦除单位：2 KiB（= hal_flash 的 HAL_FLASH_SECTOR_SIZE）。 */
#define BOOTIF_SECTOR_SIZE   (0x00000800UL)
/** @brief 编程 phrase：8 B（= hal_flash 的 HAL_FLASH_PHRASE_SIZE）。 */
#define BOOTIF_PHRASE_SIZE   (8UL)

/* ================================================================
 * 2 三个 PFlash 分区 —— 必须无缝、无重叠地覆盖整个 1 MiB
 * ================================================================ */

/** @brief Boot 起始（复位向量所在）。 */
#define BOOTIF_BOOT_BASE     (0x00000000UL)
/** @brief Boot 大小：64 KiB。 */
#define BOOTIF_BOOT_SIZE     (0x00010000UL)
/** @brief App A 槽起始。 */
#define BOOTIF_APP_A_BASE    (0x00010000UL)
/** @brief App B 槽起始。 */
#define BOOTIF_APP_B_BASE    (0x00088000UL)
/** @brief 单个 App 槽大小：480 KiB。A/B 必须等大——等大是回退的前提。 */
#define BOOTIF_APP_SIZE      (0x00078000UL)

/* ================================================================
 * 3 App bank 内偏移（相对各自 bank 起始）
 * ================================================================ */

/** @brief 向量表大小：1 KiB = 256 项 × 4 B（实测 `__Vectors_Size`）。 */
#define BOOTIF_APP_VECTOR_SIZE   (0x00000400UL)
/** @brief 镜像头起始偏移（= 向量表大小），32 B 头，格式见 `app_hdr.h`。 */
#define BOOTIF_APP_HEADER_OFF    (0x00000400UL)
/** @brief 镜像头大小：32 B。 */
#define BOOTIF_APP_HEADER_SIZE   (0x00000020UL)
/** @brief 代码起始偏移：镜像头之后（0x420）。 */
#define BOOTIF_APP_CODE_OFF      (BOOTIF_APP_HEADER_OFF + BOOTIF_APP_HEADER_SIZE)

/* ================================================================
 * 4 DFlash 与 PARAM 双槽
 * ================================================================ */

/** @brief DFlash 基址。 */
#define BOOTIF_DFLASH_BASE          (0x10000000UL)
/** @brief EEE 使能时仅低 128 KiB 可编程（上板实测 `s_eeevld=1`）。 */
#define BOOTIF_DFLASH_USABLE_SIZE   (0x00020000UL)

/** @brief PARAM 槽 A 的绝对地址（由 nvm_layout.h 的偏移换算，不另行定义偏移）。 */
#define BOOTIF_PARAM_A_ADDR  (BOOTIF_DFLASH_BASE + (unsigned long)NVM_PARAM_SEC_A_OFFSET)
/** @brief PARAM 槽 B 的绝对地址。 */
#define BOOTIF_PARAM_B_ADDR  (BOOTIF_DFLASH_BASE + (unsigned long)NVM_PARAM_SEC_B_OFFSET)

/* ================================================================
 * 4.5 SRAM 请求字 —— boot/app 同址共享，复位不清（T21 决策 2 修订版）
 * ================================================================
 *
 * ⚠ 地址是 0x2000EFF0（SRAM_U 最顶 16 B），**不是** T21-2 初版的 0x1FFFFFF0。
 *   修订理由（2026-11-04，依据跑通工程 H:/frame 的同一手法实测验证）：
 *   startup_M014x.S 的 ECC 初始化循环**只认一个连续区间** [__RAM_START, __RAM_END]，
 *   且 SDK 启动文件**禁止修改**。SRAM_L 与 SRAM_U 物理连续，0x1FFFFFF0 落在
 *   连续区间**中间**——单一 __RAM_END 无法把它豁免，除非拆循环（= 改 SDK，违约）。
 *   而把请求字放到整段 SRAM 的**最顶部**，只需在 ICF 里把 __RAM_END 收到
 *   0x2000EFEF，ECC 循环就天然停在请求字之前——SDK 一行不动。
 *   冷启动误读风险由 Boot 侧兜底：仅当复位原因 = 软件复位才读请求字，
 *   其余原因一律先写 0（写入同时初始化该地址的 ECC）。
 */
/** @brief 请求字地址（SRAM_U 最顶 16 B，ICF 的 __RAM_END 收在它之前）。 */
#define BOOTIF_RAM_FLAG_ADDR   (0x2000EFF0UL)
/** @brief 请求字区大小：16 B（SRAM_U 顶到底）。 */
#define BOOTIF_RAM_FLAG_SIZE   (0x00000010UL)
/** @brief SRAM_U 开区间上界（0x2000EFFF + 1）：请求字区必须顶满。 */
#define BOOTIF_SRAM_U_TOP      (0x2000F000UL)
/** @brief 请求魔数（word0；boot 只认这个值）。 */
#define BOOTIF_RAM_FLAG_MAGIC  (0x55AAAA55UL)

/* ================================================================
 * 5 编译期断言 —— 任何一条不成立都必须在编译时报错
 * ================================================================ */

/* 5.1 三段无缝覆盖 1 MiB。最后一条尤其关键：它同时证明"没有浪费空间"和"没有越界"。
 *     少写这一条，App B 结束后剩下的空间就成了无人管辖的灰色地带。 */
_Static_assert((BOOTIF_BOOT_BASE + BOOTIF_BOOT_SIZE) == BOOTIF_APP_A_BASE,
               "APP A must directly follow BOOT");
_Static_assert((BOOTIF_APP_A_BASE + BOOTIF_APP_SIZE) == BOOTIF_APP_B_BASE,
               "APP B must directly follow APP A");
_Static_assert((BOOTIF_APP_B_BASE + BOOTIF_APP_SIZE) == (BOOTIF_PFLASH_BASE + BOOTIF_PFLASH_SIZE),
               "APP B must end exactly at the end of PFlash");

/* 5.2 所有分区起始必须按擦除单位对齐。
 *     未对齐的表现不是编译错，而是"擦除时顺手擦掉了前一个分区的一个扇区"。 */
_Static_assert(((BOOTIF_BOOT_BASE % BOOTIF_SECTOR_SIZE) == 0UL) &&
               ((BOOTIF_APP_A_BASE % BOOTIF_SECTOR_SIZE) == 0UL) &&
               ((BOOTIF_APP_B_BASE % BOOTIF_SECTOR_SIZE) == 0UL),
               "partition base not sector aligned");

/* 5.3 分区尺寸也必须是扇区整数倍，否则末尾会剩半个扇区无法归属。 */
_Static_assert(((BOOTIF_BOOT_SIZE % BOOTIF_SECTOR_SIZE) == 0UL) &&
               ((BOOTIF_APP_SIZE  % BOOTIF_SECTOR_SIZE) == 0UL),
               "partition size not multiple of sector");

/* 5.4 镜像头必须完整落在 bank 内，且代码起始 phrase 对齐。
 *     头与代码错位的表现是"Boot 读到的是半个头"或"从头的中间开始执行"。 */
_Static_assert((BOOTIF_APP_HEADER_OFF + BOOTIF_APP_HEADER_SIZE) <= BOOTIF_APP_SIZE,
               "app header outside bank");
_Static_assert((BOOTIF_APP_HEADER_SIZE % BOOTIF_PHRASE_SIZE) == 0UL,
               "app header size not phrase aligned");
_Static_assert((BOOTIF_APP_CODE_OFF % BOOTIF_PHRASE_SIZE) == 0UL,
               "code start must be phrase aligned (8 B)");
_Static_assert(BOOTIF_APP_CODE_OFF > BOOTIF_APP_VECTOR_SIZE,
               "code start must not overlap vector table");

/* 5.5 PARAM 两个槽必须都落在 DFlash 低 128 KiB 内。
 *
 *     ⚠ 这里**不能**写成 `#define ADDR (base + off)` 再断言 `ADDR == (base + off)` ——
 *     那条断言永远为真，等于没写。检查的必须是"偏移量 + 长度"这个实际约束：
 *     越过 EEE 分界的后果是"写进去读不出来"，而且换一颗 EEE 配置不同的片子才暴露。 */
_Static_assert((((unsigned long)NVM_PARAM_SEC_A_OFFSET) + (unsigned long)NVM_PARAM_SEC_SIZE_BYTES)
                   <= BOOTIF_DFLASH_USABLE_SIZE,
               "PARAM sector A outside the usable low 128 KiB of DFlash");
_Static_assert((((unsigned long)NVM_PARAM_SEC_B_OFFSET) + (unsigned long)NVM_PARAM_SEC_SIZE_BYTES)
                   <= BOOTIF_DFLASH_USABLE_SIZE,
               "PARAM sector B outside the usable low 128 KiB of DFlash");

/* 5.6 PARAM 两槽不得重叠（nvm_layout.h 已验，这里从绝对地址侧再确认一次：
 *     两处独立推导出同一结论，才有资格说"没漂移"）。 */
_Static_assert((BOOTIF_PARAM_A_ADDR + (unsigned long)NVM_PARAM_SEC_SIZE_BYTES) <= BOOTIF_PARAM_B_ADDR,
               "PARAM sector A overlaps sector B when mapped to DFlash addresses");

/* 5.7 请求字必须顶满 SRAM_U 最顶 16 B 且不越界——它之所以能免于 ECC 清零，
 *     全靠"__RAM_END 收到 0x2000EFEF、请求字在其后到顶"。位置哪怕往下挪 4 B，
 *     这个机制就不成立，只能回"改 SDK 拆循环"的死路。 */
_Static_assert((BOOTIF_RAM_FLAG_ADDR % BOOTIF_PHRASE_SIZE) == 0UL,
               "RAM flag address must be 8 B aligned");
_Static_assert((BOOTIF_RAM_FLAG_ADDR + BOOTIF_RAM_FLAG_SIZE) == BOOTIF_SRAM_U_TOP,
               "RAM flag zone must end exactly at SRAM_U top");

#endif /* BCM_BOOTIF_BOOT_LAYOUT_H */
