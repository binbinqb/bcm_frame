/**
 * @file    det_cmd.c
 * @brief   Det 命令面：`det [n] | stat | clear`
 *
 * @details **这是 Det 的唯一出口**。Det 不通过 UDS 暴露，理由很实际：
 *          排查底层问题（CAN 收不到、I2C NACK、初始化失败）时，UDS 往往**正是**
 *          那条还没跑通的路径，而且还要先建会话、解锁。shell 已经在串口上，
 *          敲一条命令就能看，这才是开发期该有的反馈速度。
 *
 * @section DET_CMD_SCOPE 与 det.c 的边界
 *
 *          记录、环形、临界区全在 `det.c`；本文件只做**取数 + 排版**。
 *          模块分类统计的数组是本文件私有的 —— 它只是"显示时怎么分组"，
 *          不属于 Det 的记录语义。把它放进 det.c 会让 Det 多背一张模块表，
 *          而那张表在编译裁剪后必然与使用者不同步。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |------|------|------|----------|
 * | V1.0.0 | 2026-11-02 | binbina | 首版：列表 / 分类统计 / 清空 |
 *
 * @ingroup bsw_diag
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "det.h"
#include "sh.h"

/** @brief `det` 不带参数时列多少条 */
#define DET_CMD_DEFAULT_N   (10U)

/** @brief 统计时最多区分多少个模块；超出的归入"其他"，不丢总数 */
#define DET_STAT_MODULE_MAX (16U)

/** @brief 按模块的累计（命令面私有） */
typedef struct {
    uint16_t module_id;
    uint32_t count;
} det_mod_count_t;

static det_mod_count_t s_mod_count[DET_STAT_MODULE_MAX];

/**
 * @brief 十进制无符号解析（shell 自含，不引 atoi/strtoul）
 * @param[in]  s  待解析字符串，非 NULL
 * @param[out] ok 解析是否成功；空串与非数字都算失败
 * @return 解析结果；失败时为 0
 */
static uint32_t parse_u32(const char *s, bool *ok)
{
    uint32_t value = 0U;
    const char *p = s;

    *ok = false;
    if ((p == NULL) || (*p == '\0')) {
        return 0U;
    }
    while (*p != '\0') {
        if ((*p < '0') || (*p > '9')) {
            return 0U;
        }
        value = (value * 10U) + (uint32_t)(*p - '0');
        p++;
    }
    *ok = true;
    return value;
}

/** @brief 列最近 @p want 条（不足则全部） */
static int cmd_det_list(uint32_t want)
{
    Det_RecordType rec;
    uint32_t used = Det_Used();
    uint32_t n = (want < used) ? want : used;
    uint32_t i;

    hal_sh_print("det: %u/%u total=%u dropped=%u\r\n",
                 (unsigned)used, (unsigned)Det_Capacity(),
                 (unsigned)Det_Total(), (unsigned)Det_Dropped());
    if (n == 0U) {
        hal_sh_print("  (无记录)\r\n");
        return 0;
    }
    hal_sh_print("  seq   at_ms  mod inst api err\r\n");
    for (i = 0U; i < n; i++) {
        if (!Det_Get(i, &rec)) {
            break;
        }
        hal_sh_print("  %-5u %-6u %-3X %-4u %-3u %u\r\n",
                     (unsigned)rec.seq, (unsigned)rec.at_ms,
                     (unsigned)rec.module_id, (unsigned)rec.instance_id,
                     (unsigned)rec.api_id, (unsigned)rec.error_id);
    }
    return 0;
}

/** @brief 按模块统计当前环内分布（不改变记录） */
static int cmd_det_stat(void)
{
    Det_RecordType rec;
    uint32_t used = Det_Used();
    uint32_t kinds = 0U;
    uint32_t overflow_mods = 0U;
    uint32_t i;
    uint32_t k;

    (void)memset(s_mod_count, 0, sizeof(s_mod_count));
    for (i = 0U; i < used; i++) {
        if (!Det_Get(i, &rec)) {
            break;
        }
        for (k = 0U; k < kinds; k++) {
            if (s_mod_count[k].module_id == rec.module_id) {
                break;
            }
        }
        if (k == kinds) {
            if (kinds >= DET_STAT_MODULE_MAX) {
                overflow_mods++;    /* 种类超上限：计入"其他"，不静默丢 */
                continue;
            }
            s_mod_count[kinds].module_id = rec.module_id;
            s_mod_count[kinds].count = 0U;
            kinds++;
        }
        s_mod_count[k].count++;
    }

    hal_sh_print("det stat: %u 条 / 容量 %u，累计 %u，覆盖 %u\r\n",
                 (unsigned)used, (unsigned)Det_Capacity(),
                 (unsigned)Det_Total(), (unsigned)Det_Dropped());
    if (kinds == 0U) {
        hal_sh_print("  (无记录)\r\n");
        return 0;
    }
    hal_sh_print("  mod  count\r\n");
    for (k = 0U; k < kinds; k++) {
        hal_sh_print("  %-4X %u\r\n", (unsigned)s_mod_count[k].module_id,
                     (unsigned)s_mod_count[k].count);
    }
    if (overflow_mods != 0U) {
        hal_sh_print("  其他 %u 条（模块种类超 %u）\r\n",
                     (unsigned)overflow_mods, (unsigned)DET_STAT_MODULE_MAX);
    }
    return 0;
}

static int cmd_det(int argc, char *argv[])
{
    if ((argc >= 2) && (argv != NULL)) {
        if (strcmp(argv[1], "stat") == 0) {
            return cmd_det_stat();
        }
        if (strcmp(argv[1], "clear") == 0) {
            Det_Clear();
            hal_sh_print("det cleared\r\n");
            return 0;
        }
        {
            bool ok = false;
            uint32_t n = parse_u32(argv[1], &ok);
            if (ok) {
                return cmd_det_list(n);
            }
        }
        /* 参数不合法时退化为默认列表，而不是报错 —— 开发期少一次输入 */
    }
    return cmd_det_list(DET_CMD_DEFAULT_N);
}

HAL_SH_EXPORT_CMD(det, cmd_det, "det [n] | stat | clear");
