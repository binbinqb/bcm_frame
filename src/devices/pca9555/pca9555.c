/**
 * @file    pca9555.c
 * @brief   PCA9555/TCA9539 同族 16 位 I²C 扩展器驱动实现
 *
 * @details 关键决定（见合同 7.1 与 T30 §5）：
 *          1. **初始化顺序**：先写安全锁存 → 清极性 → 再开放输出方向 → 回读方向寄存器校验。
 *             方向开放前引脚仍是输入态，外部上下拉保证安全。
 *          2. **写输出只写变化端口**：RMW 的"读"用本地影子，不读芯片（输出寄存器读回是
 *             锁存值，不是引脚；用它当反馈会制造假证据）。
 *          3. **失败即失效**：任何 I²C 错误都使 ready=0、shadow_valid=0、代际 +1；
 *             恢复必须显式 `recover()`，不自动重试。
 *          4. **零实例不定义状态数组**：EVK 无扩展器。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @ingroup devices
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-10-30 | binbina | 首版：初始化顺序/批读/影子掩码写/失效与恢复 |
 * | V1.1.0 | 2026-10-30 | binbina | `init` 校验型号与 `ext_pull`；新增 `pca9555_get_caps()`（PCA9555 有内部上拉 / TCA9539 没有） |
 */

#include "pca9555.h"

#include <stddef.h>

#include "periph/cfg_io.h"

/** @brief 一个扩展器的运行时状态 */
typedef struct {
    uint16_t generation;
    uint16_t shadow;
    int16_t  last_error;
    uint8_t  ready;
    uint8_t  shadow_valid;
} pca9555_rt_t;

static pca9555_rt_t             s_rt[PCA9555_MAX_DEVS];
static const cfg_io_expander_t *s_cfg;
static uint8_t                  s_num;
static uint8_t                  s_inited;

/** @brief bus → HAL 对象（当前平台只有 I²C0；其它编号明确拒绝，不猜） */
static hal_i2c_t *bus_obj(uint8_t bus)
{
    if (bus == 0U) {
        return &hal_i2c0;
    }
    return NULL;
}

/** @brief 一个实例的失效处理（错误码独立保存，代际 +1） */
static void invalidate(uint8_t id, hal_status_t err)
{
    s_rt[id].ready = 0U;
    s_rt[id].shadow_valid = 0U;
    s_rt[id].generation++;
    s_rt[id].last_error = (int16_t)err;
}

/** @brief 读两个端口（自动递增地址） */
static hal_status_t read_regs(hal_i2c_t *bus, uint8_t addr, uint8_t reg, uint16_t *val)
{
    uint8_t buf[2];
    hal_status_t rc;

    rc = hal_i2c_mem_read(bus, (uint16_t)addr, reg, buf, 2U);
    if (rc != HAL_OK) {
        return rc;
    }
    *val = (uint16_t)buf[0] | ((uint16_t)buf[1] << 8U);
    return HAL_OK;
}

/** @brief 写两个端口（自动递增地址） */
static hal_status_t write_regs(hal_i2c_t *bus, uint8_t addr, uint8_t reg, uint16_t val)
{
    uint8_t buf[2];

    buf[0] = (uint8_t)(val & 0xFFU);
    buf[1] = (uint8_t)((val >> 8U) & 0xFFU);
    return hal_i2c_mem_write(bus, (uint16_t)addr, reg, buf, 2U);
}

/**
 * @brief 配置一个实例：锁存 → 极性 → 方向 → 回读
 * @note 任一步失败都 invalidate；成功后代际 +1、影子=out_init。
 */
static hal_status_t configure(uint8_t id)
{
    const cfg_io_expander_t *d = &s_cfg[id];
    hal_i2c_t *bus = bus_obj(d->bus);
    uint16_t dir;
    uint16_t rd = 0U;
    uint8_t probe = 0U;
    hal_status_t rc;

    s_rt[id].generation++;
    s_rt[id].ready = 0U;
    s_rt[id].shadow_valid = 0U;
    if (bus == NULL) {
        s_rt[id].last_error = (int16_t)HAL_ERR_NOT_SUPPORTED;
        return HAL_ERR_NOT_SUPPORTED;
    }

    rc = hal_i2c_mem_read(bus, (uint16_t)d->addr7, PCA9555_REG_INPUT0, &probe, 1U);
    if (rc != HAL_OK) {
        invalidate(id, rc);
        return rc;
    }
    rc = write_regs(bus, d->addr7, PCA9555_REG_OUTPUT0, d->out_init);
    if (rc != HAL_OK) {
        invalidate(id, rc);
        return rc;
    }
    rc = write_regs(bus, d->addr7, PCA9555_REG_POLAR0, 0x0000U);
    if (rc != HAL_OK) {
        invalidate(id, rc);
        return rc;
    }
    dir = (uint16_t)(~d->out_mask);     /* 1=输入，0=输出 */
    rc = write_regs(bus, d->addr7, PCA9555_REG_CONFIG0, dir);
    if (rc != HAL_OK) {
        invalidate(id, rc);
        return rc;
    }
    rc = read_regs(bus, d->addr7, PCA9555_REG_CONFIG0, &rd);
    if (rc != HAL_OK) {
        invalidate(id, rc);
        return rc;
    }
    if (rd != dir) {
        invalidate(id, HAL_ERR_HARDWARE);
        return HAL_ERR_HARDWARE;
    }
    s_rt[id].shadow = d->out_init;
    s_rt[id].shadow_valid = 1U;
    s_rt[id].ready = 1U;
    s_rt[id].last_error = 0;
    return HAL_OK;
}

hal_status_t pca9555_init(void)
{
    uint16_t num = 0U;
    uint8_t i;

    if (s_inited != 0U) {
        return HAL_ERR_ALREADY_INIT;
    }
    s_cfg = cfg_io_expanders(&num);
    if (num > (uint16_t)PCA9555_MAX_DEVS) {
        return HAL_ERR_PARAM;
    }
    s_num = (uint8_t)num;
    if (s_num == 0U) {
        s_inited = 1U;      /* 空配置：成功、零 I²C 调用 */
        return HAL_OK;
    }
    if (s_cfg == NULL) {
        return HAL_ERR_PARAM;
    }
    for (i = 0U; i < s_num; i++) {
        if ((s_cfg[i].addr7 > 0x7FU) || (bus_obj(s_cfg[i].bus) == NULL)) {
            return HAL_ERR_PARAM;
        }
        /* 型号必须是认识的：未知型号的电气差异（尤其上拉）没法假设，
         * 猜错就会让"开路诊断"在硬件上根本不成立。 */
        if ((s_cfg[i].kind != PCA9555_KIND_PCA9555) &&
            (s_cfg[i].kind != PCA9555_KIND_TCA9539)) {
            return HAL_ERR_PARAM;
        }
        if (s_cfg[i].ext_pull > 1U) {
            return HAL_ERR_PARAM;
        }
    }
    for (i = 0U; i < s_num; i++) {
        hal_status_t rc = configure(i);
        if (rc != HAL_OK) {
            return rc;      /* 首个失败实例的错误；未置 s_inited，允许重试 */
        }
    }
    s_inited = 1U;
    return HAL_OK;
}

uint8_t pca9555_count(void)
{
    return s_num;
}

hal_status_t pca9555_read_inputs(uint8_t id, uint16_t *bits)
{
    hal_status_t rc;
    uint16_t v = 0U;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((bits == NULL) || (id >= s_num)) {
        return HAL_ERR_PARAM;
    }
    if (s_rt[id].ready == 0U) {
        return HAL_ERR_NOT_READY;
    }
    rc = read_regs(bus_obj(s_cfg[id].bus), s_cfg[id].addr7, PCA9555_REG_INPUT0, &v);
    if (rc != HAL_OK) {
        invalidate(id, rc);
        return rc;
    }
    *bits = v;
    return HAL_OK;
}

hal_status_t pca9555_write_outputs(uint8_t id, uint16_t value, uint16_t mask)
{
    const cfg_io_expander_t *d;
    uint16_t next;
    uint16_t changed;
    hal_i2c_t *bus;
    hal_status_t rc;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (id >= s_num) {
        return HAL_ERR_PARAM;
    }
    if (s_rt[id].ready == 0U) {
        return HAL_ERR_NOT_READY;
    }
    if (s_rt[id].shadow_valid == 0U) {
        return HAL_ERR_NOT_READY;   /* 无可信 RMW 基准，禁止盲写 */
    }
    d = &s_cfg[id];
    mask = (uint16_t)(mask & d->out_mask);
    if (mask == 0U) {
        return HAL_OK;              /* 没有输出位要更新 */
    }
    next = (uint16_t)((s_rt[id].shadow & (uint16_t)(~mask)) | (value & mask));
    changed = (uint16_t)(next ^ s_rt[id].shadow);
    if (changed == 0U) {
        return HAL_OK;              /* 同值：不碰总线 */
    }
    bus = bus_obj(d->bus);

    if ((changed & 0x00FFU) != 0U) {
        uint8_t lo = (uint8_t)(next & 0xFFU);
        rc = hal_i2c_mem_write(bus, (uint16_t)d->addr7, PCA9555_REG_OUTPUT0, &lo, 1U);
        if (rc != HAL_OK) {
            invalidate(id, rc);
            return rc;
        }
    }
    if ((changed & 0xFF00U) != 0U) {
        uint8_t hi = (uint8_t)((next >> 8U) & 0xFFU);
        rc = hal_i2c_mem_write(bus, (uint16_t)d->addr7, (uint8_t)(PCA9555_REG_OUTPUT0 + 1U), &hi, 1U);
        if (rc != HAL_OK) {
            /* 可能已部分写入：影子失效，不声称恢复原值（合同 5.3.3） */
            invalidate(id, rc);
            return rc;
        }
    }
    s_rt[id].shadow = next;
    return HAL_OK;
}

hal_status_t pca9555_get_status(uint8_t id, pca9555_status_t *st)
{
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((st == NULL) || (id >= s_num)) {
        return HAL_ERR_PARAM;
    }
    st->generation = s_rt[id].generation;
    st->shadow = s_rt[id].shadow;
    st->last_error = s_rt[id].last_error;
    st->ready = s_rt[id].ready;
    st->shadow_valid = s_rt[id].shadow_valid;
    return HAL_OK;
}

hal_status_t pca9555_get_caps(uint8_t id, pca9555_caps_t *out)
{
    const cfg_io_expander_t *d;

    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if ((out == NULL) || (id >= s_num) || (s_cfg == NULL)) {
        return HAL_ERR_PARAM;
    }
    d = &s_cfg[id];
    out->kind = d->kind;
    out->internal_pullup = (d->kind == PCA9555_KIND_PCA9555) ? 1U : 0U;
    out->ext_pull = (d->ext_pull != 0U) ? 1U : 0U;
    out->open_detect = ((out->internal_pullup != 0U) || (out->ext_pull != 0U)) ? 1U : 0U;
    return HAL_OK;
}

hal_status_t pca9555_recover(uint8_t id)
{
    if (s_inited == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (id >= s_num) {
        return HAL_ERR_PARAM;
    }
    return configure(id);
}
