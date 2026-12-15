/**
 * @file ac6.h
 * @brief AC6 需要先取得配置数组的完整元素类型，并适配 IAR 弱符号。
 * @par 修改记录
 * | 版本 | 日期 | 作者 | 变更说明 |
 * |---|---|---|---|
 * | V1.0.0 | 2026-12-15 | binbina | 提供 Keil 工程局部兼容层 |
 */
#ifndef EVK_AC6_H
#define EVK_AC6_H
#ifndef __weak
#define __weak __attribute__((weak))
#endif
#include "hal_types.h"
#include "hal_clock.h"
#include "hal_cmu.h"
#endif
