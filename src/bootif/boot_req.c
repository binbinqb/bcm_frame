/**
 * @file    boot_req.c
 * @brief   软件复位请求字实现（4 个 32 位字，word0 = 魔数）。
 * @details 读写顺序与安全前提见 `boot_req.h` 的 @ref BOOT_REQ_ECC。
 * @author  binbina
 * @version 1.0.0
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|首版：0x2000EFF0，读侧受复位原因门控|
 */

#include "boot_req.h"
#include "boot_layout.h"

/** @brief 请求字区视图：4 个字，只有 word0 承载语义，其余保持 0 便于事后判读。 */
static volatile uint32_t *const s_flag =
    (volatile uint32_t *)(uintptr_t)BOOTIF_RAM_FLAG_ADDR;

void boot_req_init(void)
{
    uint32_t i;

    /* 逐字写 0：写操作同时建立该行 ECC。**不要**改成 memset ——
     * 编译器可能换成别的宽度/顺序，而这里要的是"这 16 B 全被写过"这件事实。 */
    for (i = 0U; i < (BOOTIF_RAM_FLAG_SIZE / 4U); i++)
    {
        s_flag[i] = 0U;
    }
}

void boot_req_arm(void)
{
    boot_req_init();                   /* 先清干净：残留的反向校验位不参与判断 */
    s_flag[0] = BOOTIF_RAM_FLAG_MAGIC;
}

boot_req_kind_t boot_req_take(bool software_reset)
{
    uint32_t word;

    if (!software_reset)
    {
        /* 非软件复位：SRAM 内容不可信，且这 16 B 可能从未被写过（读会触发 ECC 错）。
         * 只写不读——写入即完成 ECC 初始化，下次软件复位就能安全读。 */
        boot_req_init();
        return BOOT_REQ_NONE;
    }

    /* 软件复位 ⇒ 上一轮固件在 main 里执行过 boot_req_init()，ECC 已初始化，可安全读。 */
    word = s_flag[0];

    /* 一次性：读完立即清账。这样即使后续跳转失败、重复进 Boot，也不会把
     * 同一个请求消费两次（例如刷写中途复位又"自动"回驻留）。 */
    boot_req_init();

    return (word == BOOTIF_RAM_FLAG_MAGIC) ? BOOT_REQ_PROGRAMMING : BOOT_REQ_NONE;
}
