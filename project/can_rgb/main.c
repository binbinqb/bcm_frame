/**
 * @file main.c
 * @brief CVM0146 裸机入口
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | Codex | 主循环处理按键帧，驱动 RGB 并回报引脚电平 |
 * | V1.1.0 | 2026-12-15 | Codex | 分离芯片启动与可移植灯控逻辑 |
 */
#include "drivers/cpu/cva/CVM014x.h"
#include "hal.h"
#include "rgb.h"

int main(void)
{
    __enable_irq();
    if ((Hal_EarlyInit() != HAL_OK) || (Hal_Init() != HAL_OK) ||
        (Hal_Start() != HAL_OK) || (rgb_start() != HAL_OK)) {
        for (;;) {
            /* 初始化失败时停止分发。 */
        }
    }
    for (;;) {
        rgb_poll();
    }
}
