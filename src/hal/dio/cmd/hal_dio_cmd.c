/**
 * @version V1.0.1
 * @file hal_dio_cmd.c
 * @brief Dio 诊断命令，使用 Port 注册表发现物理引脚。
 *
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.1 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */
#include "hal_dio.h"

#include <string.h>

#include "sh.h"

/** @brief 列出引脚元数据；模拟/复用脚的电平显示为不可读取。 */
static void list_pins(void)
{
    size_t index;

    hal_sh_print("%-12s %-8s %-4s %-6s %s\r\n", "NAME", "LEVEL", "RW", "RC", "BIND");
    for (index = 0U; index < hal_port_count(); index++) {
        HalPort_HandleType pin = hal_port_at(index);
        bool level = false;
        hal_status_t status = hal_dio_read(pin, &level);
        const char *display_level = "N/A";

        if (status == HAL_OK) {
            display_level = level ? "1" : "0";
        }
        hal_sh_print("%-12s %-8s %-4s %-6d %s\r\n",
                     pin->name, display_level,
                     hal_port_mode_is_output(pin->mode) ? "RW" : "RO",
                     (int)status, pin->bind);
    }
}

/**
 * @brief 执行 dio list 或 dio name [0|1|t]。
 * @param [in] argc Shell 提供的参数个数，至少包含命令名。
 * @param [in] argv Shell 提供的非空、以零结束的参数数组。
 * @return 0 表示命令成功；-1 表示参数、句柄或 Dio 操作失败。
 */
static int shell_dio(int argc, char *argv[])
{
    HalPort_HandleType pin;
    hal_status_t status;
    bool level = false;

    if ((argc < 2) || (argc > 3)) {
        hal_sh_print("dio list | dio <name> [0|1|t]\r\n");
        return -1;
    }
    if ((argc == 2) && (strcmp(argv[1], "list") == 0)) {
        list_pins();
        return 0;
    }
    pin = hal_port_find(argv[1]);
    if (pin == NULL) {
        hal_sh_print("dio: '%s' not found\r\n", argv[1]);
        return -1;
    }
    if (argc == 2) {
        status = hal_dio_read(pin, &level);
        if (status == HAL_OK) {
            hal_sh_print("%s = %d\r\n", argv[1], level ? 1 : 0);
        } else {
            hal_sh_print("%s read rc=%d\r\n", argv[1], (int)status);
        }
    } else if (strcmp(argv[2], "t") == 0) {
        status = hal_dio_toggle(pin);
        hal_sh_print("%s toggle rc=%d\r\n", argv[1], (int)status);
    } else if ((strcmp(argv[2], "0") == 0) || (strcmp(argv[2], "1") == 0)) {
        level = (strcmp(argv[2], "1") == 0);
        status = hal_dio_write(pin, level);
        hal_sh_print("%s = %d rc=%d\r\n", argv[1], level ? 1 : 0, (int)status);
    } else {
        hal_sh_print("dio: invalid value '%s'\r\n", argv[2]);
        return -1;
    }
    return (status == HAL_OK) ? 0 : -1;
}

HAL_SH_EXPORT_CMD(dio, shell_dio, "dio -- list | name [0|1|t]");
