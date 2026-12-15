/**
 * @file hal_i2c0_cvm014x.c
 * @brief I2C0 主机轮询。事务失败后清理 FIFO，恢复失败锁存故障。
 * @author  binbina
 * @version V1.0.6
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.3 | 2026-10-28 | binbina | codex 评审 F-i2c 收口（2 P0 + 2 P1）：①〔P0〕`i2c_bus_recover()` 改返回状态，ABORT 未在预算内自清 ⇒ 置 `faulted`，四个 API 直返 `HAL_ERR_HARDWARE`（原实现恢复失败仍复用控制器，下次事务会在仍忙时改 TAR）；②〔P0〕`read`/`mem_read` 补 `wait_stop_det`（原来收齐字节就返回，控制器仍忙时被下一次 `set_target_address` 打断）；③〔P1〕`wait_rxfifo_not_empty` 改三态，等待期间看 abort —— 原来地址 NACK 被记成 TIMEOUT（实测 `probe 0x51 -> err -4` 而 `nack=0`）；④〔P1〕两条 read 路径改**发一条收一条**（RX FIFO 仅 16 深，两段式在 len>16 会互相死等，而合同写的是 len ≤ 256） |
 * | V1.0.2 | 2026-10-28 | binbina | 修 IM-01（台架实测）：**失败路径不复位控制器** ⇒ 一次 NACK 之后，TX FIFO 里残留的读命令会在下个事务被发出去，现象是"探完不存在的地址，再探真实设备也报 NACK，第二次才恢复"。新增 `i2c_bus_recover()`（ABORT 位清 TX FIFO + 读空 RX FIFO + 清 TX_ABRT），并把 17 处错误返回统一收口到 `i2c_fail()` —— 逐个手写既易漏，将来加分支也会忘 |
 * | V1.0.1 | 2026-10-26 | binbina | 修 H01：mem_write 长度检查由 `(len+1U) > I2C_MEM_BUF_SIZE` 改为减法形式 `len > HAL_I2C_MAX_LEN`，消除 len==UINT32_MAX 时加法回绕绕过检查、导致 257 字节栈数组越界的缺陷；补齐文件头 @author/修改记录 |
 * | V1.0.0 | 2026-10-26 | binbina | 初版：I2C0 Master 轮询读写 + 寄存器读写 + 诊断统计 |
 * | V1.0.4 | 2026-12-15 | binbina | 保留故障直到恢复与配置完成，检查七位地址及 SDK 分频范围 |
 * | V1.0.5 | 2026-12-15 | binbina | 四个总线 API 的重复前置检查收敛到 i2c_xfer_check，契约判据单点维护 |
 * | V1.0.6 | 2026-12-15 | binbina | 精简注释：删除过程性说明与历史叙述，保留接口契约；使用与排查经验归入模块 readme |
 */

#include "hal_i2c.h"
#include "hal_clock.h"

#include "drivers/i2c/i2c_drv.h"
#include "drivers/cpu/cva/CVM014x.h"

#define I2C_DATA_CMD_STOP_BIT       (0x00000200UL)   /* bit[9]: 随本字节发 STOP  */
#define I2C_DATA_CMD_RESTART_BIT    (0x00000400UL)   /* bit[10]: 随本字节发 RESTART */
#define I2C_DATA_CMD_READ_BIT       (0x00000100UL)   /* bit[8]: 读命令(=1) */

/* TX/RX FIFO 深度(DesignWare I2C IP 固定值) */
#define I2C_TX_FIFO_DEPTH           (16U)
#define I2C_RX_FIFO_DEPTH           (16U)

/* 轮询超时(循环计数, 覆盖最慢 100kHz 传输) */
#define I2C_POLL_TIMEOUT            (1000000UL)

/* mem_write 合并缓冲: 1 字节地址 + 数据 */
#define I2C_MEM_BUF_SIZE            (HAL_I2C_MAX_LEN + 1U)

static I2cDrvType s_drv;           /* I2C 驱动对象(绑定 I2C 寄存器) */

/** @brief 等待 TX FIFO 有空间(轮询减计数超时) */
static bool wait_txfifo_not_full(uint32_t *timeout)
{
    I2cRegType *reg = s_drv.reg;

    while (I2cReg_GetTxFifoLevel(reg) >= I2C_TX_FIFO_DEPTH) {
        if (*timeout == 0UL) {
            return false;
        }
        (*timeout)--;
    }
    return true;
}

/** @brief 等待 TX FIFO 全空(所有命令发完) */
static bool wait_txfifo_empty(uint32_t *timeout)
{
    I2cRegType *reg = s_drv.reg;

    while (I2cReg_GetTxFifoLevel(reg) > 0U) {
        if (*timeout == 0UL) {
            return false;
        }
        (*timeout)--;
    }
    return true;
}

/** @brief 等待 STOP_DET 置位(传输完成), 命中后读 CLR_STOP_DET 清除 */
static bool wait_stop_det(uint32_t *timeout)
{
    while (!I2cReg_GetInterruptRawStatus(s_drv.reg,
                                         I2C_INTR_STAT_STOP_DET_MASK)) {
        if (*timeout == 0UL) {
            return false;
        }
        (*timeout)--;
    }
    /* 清 STOP_DET: 读 CLR_STOP_DET 寄存器 */
    (void)s_drv.reg->CLR_STOP_DET;
    return true;
}

/** @brief 检查 TX_ABRT(含 NACK); 命中则读 CLR_TX_ABRT 清除 @return true=发生了 abort */
static bool check_tx_abort(void)
{
    uint32_t abrt_src;

    abrt_src = s_drv.reg->TX_ABRT_SOURCE;
    if (abrt_src != 0UL) {
        /* 读 CLR_TX_ABRT 清除中断 + 清 TX_ABRT_SOURCE */
        (void)s_drv.reg->CLR_TX_ABRT;
        return true;   /* 发生了 abort(含 NACK) */
    }
    return false;
}

/** @brief 等 RX FIFO 的结果（三态：区分 NACK 与真超时） */
typedef enum {
    I2C_WAIT_OK = 0,    /**< FIFO 已有数据 */
    I2C_WAIT_TIMEOUT,   /**< 轮询预算耗尽 */
    I2C_WAIT_ABORT      /**< 控制器已 abort（含 NACK），数据不会再来 */
} i2c_wait_t;

static i2c_wait_t wait_rxfifo_not_empty(uint32_t *timeout)
{
    I2cRegType *reg = s_drv.reg;

    while (I2cReg_GetRxFifoLevel(reg) == 0U) {
        if (check_tx_abort()) {
            return I2C_WAIT_ABORT;      /* 已清 abort 标志，调用方直接用本结果 */
        }
        if (*timeout == 0UL) {
            return I2C_WAIT_TIMEOUT;
        }
        (*timeout)--;
    }
    return I2C_WAIT_OK;
}

/** @brief 设置从设备地址(DesignWare I2C 要求: 先 disable → 改 TAR → 再 enable) */
static void set_target_address(uint16_t addr)
{
    /* DesignWare I2C: 必须先 disable 再改 TAR, 改完再 enable */
    I2cReg_SetModuleEnable(s_drv.reg, false);
    I2cReg_SetTargetAddress(s_drv.reg, addr);
    I2cReg_SetModuleEnable(s_drv.reg, true);
}

/**
 * @brief 总线恢复：清掉残留命令与残留数据（只在校验失败/超时后调用）
 * @note 正常路径不要调：abort 会在总线上插入一个 STOP，破坏本来正常的时序。
 */
static bool i2c_bus_recover(void)
{
    uint32_t guard;
    bool ok;

    /* 1) ABORT：硬件先产生 STOP、清 TX FIFO，然后自清该位 */
    I2cReg_SetAbortReq(s_drv.reg);
    guard = I2C_POLL_TIMEOUT;
    while (((s_drv.reg->ENABLE & I2C_ENABLE_ABORT_MASK) != 0UL) && (guard > 0U)) {
        guard--;
    }

    ok = ((s_drv.reg->ENABLE & I2C_ENABLE_ABORT_MASK) == 0UL);

    /* 2) 读空 RX FIFO（上限取深度 + 1，防异常时死循环） */
    guard = I2C_RX_FIFO_DEPTH + 1U;
    while ((I2cReg_GetRxFifoLevel(s_drv.reg) > 0U) && (guard > 0U)) {
        (void)I2cReg_GetData(s_drv.reg);
        guard--;
    }

    /* 3) 清 abort 标志（read-to-clear） */
    (void)s_drv.reg->TX_ABRT_SOURCE;
    (void)s_drv.reg->CLR_TX_ABRT;

    return ok && (I2cReg_GetRxFifoLevel(s_drv.reg) == 0U);
}

/**
 * @brief 统一的错误出口：先恢复总线与计数，再返回错误码
 * @param [in] self 实例
 * @param [in] err HAL_ERR_I2C_NACK 或 HAL_ERR_TIMEOUT
 * @return 原样返回 @p err（方便调用方 `return i2c_fail(...)`）
 */
static hal_status_t i2c_fail(hal_i2c_t *self, hal_status_t err)
{
    if (!i2c_bus_recover()) {
        self->faulted = 1U;
    }
    if (err == HAL_ERR_I2C_NACK) {
        self->diag.nack_count++;
    } else {
        self->diag.timeout_count++;
    }
    self->diag.last_error = err;
    return err;
}

/**
 * @brief 四个总线 API 的公共前置检查（初始化、故障锁存、7 位地址、缓冲与长度）
 * @return HAL_OK 可访问硬件；否则为对应错误码
 */
static hal_status_t i2c_xfer_check(const hal_i2c_t *self, uint16_t slave_addr,
                                   const void *data, uint32_t len)
{
    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }
    if (self->faulted != 0U) {
        return HAL_ERR_HARDWARE;   /* 总线恢复失败过，见 HAL_I2C_FAULT */
    }
    if (slave_addr > 0x7FU) {
        return HAL_ERR_PARAM;
    }
    if ((data == NULL) || (len == 0U) || (len > HAL_I2C_MAX_LEN)) {
        return HAL_ERR_PARAM;
    }
    return HAL_OK;
}

/* API 实现 */

/**
 * @brief 初始化 I2C0(Master, 7-bit, 轮询模式)
 * @param [in] self I2C0 实例对象
 * @param [in] baudrate SCL 频率(Hz), 100k 走标准模式, 其余走快速模式
 * @return @ref hal_status_t
 * @retval HAL_OK 成功(重复调用幂等返回)
 * @retval HAL_ERR_HARDWARE 时钟使能失败
 */
static hal_status_t i2c_init(hal_i2c_t *self, uint32_t baudrate)
{
    I2cDrv_InitCfgType cfg;
    uint32_t freq;

    if ((baudrate == 0U) || (baudrate > I2CDRV_FASTSPEED_UPPER_FREQ_VALUE)) {
        return HAL_ERR_PARAM;
    }
    if ((self->initialized != 0U) && (self->faulted == 0U)) {
        return (self->baudrate == baudrate) ? HAL_OK : HAL_ERR_ALREADY_INIT;
    }

    if (hal_clock_enable(HAL_CLOCK_I2C, &freq) != HAL_OK) {
        return HAL_ERR_HARDWARE;
    }
    /* SDK 将分频值缩窄到 16 位，再平分为高、低电平。 */
    if (((freq / baudrate) < 2U) || ((freq / baudrate) > UINT16_MAX)) {
        return HAL_ERR_PARAM;
    }
    if ((self->initialized != 0U) && (self->faulted != 0U) && !i2c_bus_recover()) {
        return HAL_ERR_HARDWARE;
    }

    /* 初始化驱动对象: 绑定 I2C 寄存器基地址 */
    I2cDrv_Init(&s_drv, I2C);

    /* 默认配置: Master, 7-bit, restart 使能 */
    I2cDrv_GetDefaultConfig(&cfg);
    cfg.basicParameters.busClockFreq  = freq;
    cfg.basicParameters.sclFreq       = baudrate;
    cfg.basicParameters.nodeMode      = I2CDRV_NODE_MODE_AS_MASTER;
    cfg.basicParameters.addressMode   = I2CDRV_ADDR_MODE_7BIT;
    cfg.basicParameters.ownAddress    = 0x75U;     /* MCU 自身地址, master 模式不关键 */
    cfg.basicParameters.targetAddress = 0x50U;     /* 默认值, 运行时每次改 TAR */
    cfg.basicParameters.restartBitEn  = true;
    cfg.basicParameters.speedMode     =
        (baudrate <= 100000UL) ? I2CDRV_SPEED_MODE_STANDARD_100KBIT
                               : I2CDRV_SPEED_MODE_FAST_400KBIT_1000KBIT;

    I2cDrv_SetConfig(&s_drv, &cfg);

    /* 禁用中断(轮询模式) */
    I2cDrv_SetInterruptReq(&s_drv, I2CDRV_ISR_SRC_ALL, false);

    self->faulted = 0U;
    self->initialized = 1U;
    self->baudrate    = baudrate;
    return HAL_OK;
}

/** @brief 反初始化 I2C0, 释放驱动(未初始化时幂等返回 HAL_OK) */
static hal_status_t i2c_deinit(hal_i2c_t *self)
{
    if (self->initialized == 0U) {
        return HAL_OK;
    }
    I2cDrv_DeInit(&s_drv);
    self->initialized = 0U;
    return HAL_OK;
}

/**
 * @brief 动态修改 SCL 波特率
 * @param [in] self I2C0 实例对象
 * @param [in] baudrate 新 SCL 频率(Hz)
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT 尚未初始化
 * @retval HAL_ERR_HARDWARE 时钟查询失败
 * @note CVA SDK 无动态改波特率 API, 通过整体重设 SetConfig 实现。
 */
static hal_status_t i2c_set_baudrate(hal_i2c_t *self, uint32_t baudrate)
{
    I2cDrv_InitCfgType cfg;
    uint32_t freq;

    if (self->initialized == 0U) {
        return HAL_ERR_NOT_INIT;
    }

    if (self->faulted != 0U) {
        return HAL_ERR_HARDWARE;
    }
    if ((baudrate == 0U) || (baudrate > I2CDRV_FASTSPEED_UPPER_FREQ_VALUE)) {
        return HAL_ERR_PARAM;
    }

    /* 重新 SetConfig 实现改波特率(CVA SDK 无动态改波特率 API) */
    I2cDrv_GetDefaultConfig(&cfg);
    if (hal_clock_enable(HAL_CLOCK_I2C, &freq) != HAL_OK) {
        return HAL_ERR_HARDWARE;
    }
    if (((freq / baudrate) < 2U) || ((freq / baudrate) > UINT16_MAX)) {
        return HAL_ERR_PARAM;
    }
    cfg.basicParameters.busClockFreq  = freq;
    cfg.basicParameters.sclFreq       = baudrate;
    cfg.basicParameters.nodeMode      = I2CDRV_NODE_MODE_AS_MASTER;
    cfg.basicParameters.addressMode   = I2CDRV_ADDR_MODE_7BIT;
    cfg.basicParameters.restartBitEn  = true;
    cfg.basicParameters.speedMode     =
        (baudrate <= 100000UL) ? I2CDRV_SPEED_MODE_STANDARD_100KBIT
                               : I2CDRV_SPEED_MODE_FAST_400KBIT_1000KBIT;

    I2cDrv_SetConfig(&s_drv, &cfg);
    I2cDrv_SetInterruptReq(&s_drv, I2CDRV_ISR_SRC_ALL, false);

    self->baudrate = baudrate;
    return HAL_OK;
}

/**
 * @brief 纯写传输: START → data[0..N-1] → STOP(阻塞)
 * @param [in] self I2C0 实例对象
 * @param [in] slave_addr 7-bit 从设备地址
 * @param [in] data 发送缓冲
 * @param [in] len 字节数(1~HAL_I2C_MAX_LEN)
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_TIMEOUT / HAL_ERR_I2C_NACK
 */
static hal_status_t i2c_write(hal_i2c_t *self, uint16_t slave_addr,
                              const uint8_t *data, uint32_t len)
{
    uint32_t timeout;
    uint32_t i;
    hal_status_t rc;

    rc = i2c_xfer_check(self, slave_addr, data, len);
    if (rc != HAL_OK) {
        return rc;
    }

    set_target_address(slave_addr);
    timeout = I2C_POLL_TIMEOUT;

    for (i = 0U; i < len; i++) {
        uint32_t cmd_val;

        if (!wait_txfifo_not_full(&timeout)) {
            return i2c_fail(self, HAL_ERR_TIMEOUT);
        }

        /* 最后一个字节带 STOP */
        cmd_val = (uint32_t)data[i];
        if (i == (len - 1U)) {
            cmd_val |= I2C_DATA_CMD_STOP_BIT;
        }
        s_drv.reg->DATA_CMD = cmd_val;
    }

    /* 等 STOP_DET = 传输完成 */
    if (!wait_stop_det(&timeout)) {
        return i2c_fail(self, HAL_ERR_TIMEOUT);
    }

    /* 检查 NACK */
    if (check_tx_abort()) {
        return i2c_fail(self, HAL_ERR_I2C_NACK);
    }

    self->diag.tx_count++;
    self->diag.last_error = HAL_OK;
    return HAL_OK;
}

/**
 * @brief 纯读传输: START → 读 N 字节 → STOP(阻塞)
 * @param [in] self I2C0 实例对象
 * @param [in] slave_addr 7-bit 从设备地址
 * @param [out] data 接收缓冲
 * @param [in] len 字节数(1~HAL_I2C_MAX_LEN)
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_TIMEOUT / HAL_ERR_I2C_NACK
 */
static hal_status_t i2c_read(hal_i2c_t *self, uint16_t slave_addr,
                             uint8_t *data, uint32_t len)
{
    uint32_t timeout;
    uint32_t i;
    hal_status_t rc;

    rc = i2c_xfer_check(self, slave_addr, data, len);
    if (rc != HAL_OK) {
        return rc;
    }

    set_target_address(slave_addr);
    timeout = I2C_POLL_TIMEOUT;

    /* 发 N 个读命令, 最后一个带 STOP */

    for (i = 0U; i < len; i++) {
        uint32_t cmd_val;

        if (!wait_txfifo_not_full(&timeout)) {
            return i2c_fail(self, HAL_ERR_TIMEOUT);
        }
        cmd_val = I2C_DATA_CMD_READ_BIT;
        if (i == (len - 1U)) {
            cmd_val |= I2C_DATA_CMD_STOP_BIT;
        }
        s_drv.reg->DATA_CMD = cmd_val;

        switch (wait_rxfifo_not_empty(&timeout)) {
        case I2C_WAIT_OK:
            break;
        case I2C_WAIT_ABORT:
            /* 真因是 abort（多为地址/数据 NACK），不是超时 —— 别记错分类 */
            return i2c_fail(self, HAL_ERR_I2C_NACK);
        default:
            return i2c_fail(self, HAL_ERR_TIMEOUT);
        }
        data[i] = I2cReg_GetData(s_drv.reg);
    }

    /* 传输收尾后残留 abort 兜底检查 */
    if (check_tx_abort()) {
        return i2c_fail(self, HAL_ERR_I2C_NACK);
    }

    timeout = I2C_POLL_TIMEOUT;
    if (!wait_stop_det(&timeout)) {
        return i2c_fail(self, HAL_ERR_TIMEOUT);
    }

    self->diag.rx_count++;
    self->diag.last_error = HAL_OK;
    return HAL_OK;
}

/**
 * @brief 寄存器写: START → [mem_addr][data...] → STOP(阻塞, 一次事务)
 * @param [in] self I2C0 实例对象
 * @param [in] slave_addr 7-bit 从设备地址
 * @param [in] mem_addr 1 字节寄存器地址(2 字节地址器件由 chip 层用 write+read 拼)
 * @param [in] data 发送缓冲
 * @param [in] len 数据字节数(1~HAL_I2C_MAX_LEN)
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_TIMEOUT / HAL_ERR_I2C_NACK
 */
static hal_status_t i2c_mem_write(hal_i2c_t *self, uint16_t slave_addr,
                                  uint8_t mem_addr,
                                  const uint8_t *data, uint32_t len)
{
    uint8_t buf[I2C_MEM_BUF_SIZE];
    uint32_t timeout;
    uint32_t total;
    uint32_t i;
    hal_status_t rc;

    rc = i2c_xfer_check(self, slave_addr, data, len);
    if (rc != HAL_OK) {
        return rc;
    }

    /* 合并: [寄存器地址][数据...] */
    buf[0] = mem_addr;
    for (i = 0U; i < len; i++) {
        buf[1U + i] = data[i];
    }
    total = len + 1U;

    set_target_address(slave_addr);
    timeout = I2C_POLL_TIMEOUT;

    for (i = 0U; i < total; i++) {
        uint32_t cmd_val;

        if (!wait_txfifo_not_full(&timeout)) {
            return i2c_fail(self, HAL_ERR_TIMEOUT);
        }

        cmd_val = (uint32_t)buf[i];
        if (i == (total - 1U)) {
            cmd_val |= I2C_DATA_CMD_STOP_BIT;
        }
        s_drv.reg->DATA_CMD = cmd_val;
    }

    if (!wait_stop_det(&timeout)) {
        return i2c_fail(self, HAL_ERR_TIMEOUT);
    }
    if (check_tx_abort()) {
        return i2c_fail(self, HAL_ERR_I2C_NACK);
    }

    self->diag.tx_count++;
    self->diag.last_error = HAL_OK;
    return HAL_OK;
}

/**
 * @brief 寄存器读: START → [mem_addr](RESTART) → 读 N 字节(STOP), 阻塞
 * @param [in] self I2C0 实例对象
 * @param [in] slave_addr 7-bit 从设备地址
 * @param [in] mem_addr 1 字节寄存器地址
 * @param [out] data 接收缓冲
 * @param [in] len 字节数(1~HAL_I2C_MAX_LEN)
 * @return @ref hal_status_t
 * @retval HAL_ERR_NOT_INIT / HAL_ERR_PARAM / HAL_ERR_TIMEOUT / HAL_ERR_I2C_NACK
 */
static hal_status_t i2c_mem_read(hal_i2c_t *self, uint16_t slave_addr,
                                 uint8_t mem_addr,
                                 uint8_t *data, uint32_t len)
{
    uint32_t timeout;
    uint32_t i;
    hal_status_t rc;

    rc = i2c_xfer_check(self, slave_addr, data, len);
    if (rc != HAL_OK) {
        return rc;
    }

    set_target_address(slave_addr);
    timeout = I2C_POLL_TIMEOUT;

    /* 第 1 步: 写寄存器地址(带 RESTART, 不带 STOP) */
    if (!wait_txfifo_not_full(&timeout)) {
        return i2c_fail(self, HAL_ERR_TIMEOUT);
    }
    s_drv.reg->DATA_CMD = (uint32_t)mem_addr | I2C_DATA_CMD_RESTART_BIT;

    /* 等 TX FIFO 空(地址字节发完) */
    if (!wait_txfifo_empty(&timeout)) {
        return i2c_fail(self, HAL_ERR_TIMEOUT);
    }

    /* 检查地址阶段 NACK */
    if (check_tx_abort()) {
        return i2c_fail(self, HAL_ERR_I2C_NACK);
    }

    /* 第 2 步: 发 N 个读命令, 最后一个带 STOP */

    for (i = 0U; i < len; i++) {
        uint32_t cmd_val;

        if (!wait_txfifo_not_full(&timeout)) {
            return i2c_fail(self, HAL_ERR_TIMEOUT);
        }
        cmd_val = I2C_DATA_CMD_READ_BIT;
        if (i == (len - 1U)) {
            cmd_val |= I2C_DATA_CMD_STOP_BIT;
        }
        s_drv.reg->DATA_CMD = cmd_val;

        switch (wait_rxfifo_not_empty(&timeout)) {
        case I2C_WAIT_OK:
            break;
        case I2C_WAIT_ABORT:
            /* 真因是 abort（多为地址/数据 NACK），不是超时 —— 别记错分类 */
            return i2c_fail(self, HAL_ERR_I2C_NACK);
        default:
            return i2c_fail(self, HAL_ERR_TIMEOUT);
        }
        data[i] = I2cReg_GetData(s_drv.reg);
    }

    if (check_tx_abort()) {
        return i2c_fail(self, HAL_ERR_I2C_NACK);
    }

    timeout = I2C_POLL_TIMEOUT;
    if (!wait_stop_det(&timeout)) {
        return i2c_fail(self, HAL_ERR_TIMEOUT);
    }

    self->diag.rx_count++;
    self->diag.last_error = HAL_OK;
    return HAL_OK;
}

/** @brief 查询当前 SCL 波特率 */
static uint32_t i2c_get_baudrate(hal_i2c_t *self)
{
    return self->baudrate;
}

/** @brief 导出诊断计数快照(tx/rx/nack/timeout/last_error) */
static void i2c_get_diag(hal_i2c_t *self, hal_i2c_diag_t *diag)
{
    if (diag != NULL) {
        *diag = self->diag;
    }
}

/* I2C0 方法表与实例 */
static const hal_i2c_ops_t hal_i2c0_ops = {
    .init         = i2c_init,
    .deinit       = i2c_deinit,
    .set_baudrate = i2c_set_baudrate,
    .write        = i2c_write,
    .read         = i2c_read,
    .mem_write    = i2c_mem_write,
    .mem_read     = i2c_mem_read,
    .get_baudrate = i2c_get_baudrate,
    .get_diag     = i2c_get_diag,
};

hal_i2c_t hal_i2c0 = {
    .obj         = { .name = "I2C0", .instance = 0U },
    .ops         = &hal_i2c0_ops,
    .initialized = 0U,
    .baudrate    = 0U,
    .diag        = { 0U, 0U, 0U, 0U, 0U, HAL_OK },
};
