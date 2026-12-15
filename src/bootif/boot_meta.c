/**
 * @file    boot_meta.c
 * @brief   Boot Meta：双副本轮换加载/提交的实现。
 * @details 提交的硬规则（设计定案 §4.3）：**只碰非权威副本**。
 * @code
 *   当前：副本0 = 有效 seq=N（权威）   副本1 = 有效 seq=N-1（或空白）
 *   提交 seq=N+1：
 *     ① 擦除 副本1          ← 权威副本0 完全不动
 *     ② 编程 副本1（含新 crc）
 *     ③ 回读比对
 *   完成：副本0=N，副本1=N+1（新权威）
 * @endcode
 *   因为权威副本从不被触碰，任何时点至少有一份可用；下一轮提交轮换方向，
 *   两扇区擦写次数长期均衡。
 *
 *   掉电矩阵（定案 §4.4）的每一条都由 scripts/tests/test_boot_meta.py
 *   在主机侧用模拟 Flash 复现，这里是实现侧的对应约束：
 *   - 擦除/编程中途掉电 ⇒ 副本 CRC 不过 ⇒ 读侧自动落回另一份；
 *   - 编程完、回读前掉电 ⇒ 新值已生效，等价提交成功；
 *   - 读侧对"CRC 不过的副本"整份作废，绝无部分接受。
 *
 * @note    内存原语自带实现（meta_memset 等）：Boot 工程不链接完整 CRT，
 *          也不与标准库同名，避免编译器内建替换带来的行为差异。
 *
 * @par 修改记录
 * |版本|日期|作者|变更说明|
 * |---|---|---|---|
 * |1.0.0|2026-11-04|binbina|P0 首版：轮换提交 + 四态状态操作|
 *
 * @author  binbina
 * @version 1.0.0
 */

#include "boot_meta.h"

#include "crc32.h"

/* ================================================================
 * 1 内存原语（静态、无 CRT 依赖）
 * ================================================================ */

/** @brief 字节置值。与标准 memset 语义一致，仅命名隔离。 */
static void meta_memset(void *dst, uint8_t value, uint32_t count)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;

    for (i = 0U; i < count; i++)
    {
        p[i] = value;
    }
}

/** @brief 字节搬运。 */
static void meta_memcpy(void *dst, const void *src, uint32_t count)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t i;

    for (i = 0U; i < count; i++)
    {
        d[i] = s[i];
    }
}

/** @brief 字节比较：相等返回 0，否则返回非 0。 */
static bool meta_memeq(const void *a, const void *b, uint32_t count)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    uint32_t i;

    for (i = 0U; i < count; i++)
    {
        if (pa[i] != pb[i])
        {
            return false;
        }
    }
    return true;
}

/* ================================================================
 * 2 记录校验
 * ================================================================ */

/** @brief 验证一份裸记录：魔数/版本/长度/state 合法 + CRC 全过才算有效。 */
static bool record_valid(const boot_meta_t *rec)
{
    uint32_t crc;

    if ((rec->magic != BOOT_META_MAGIC) ||
        (rec->format_version != BOOT_META_FORMAT_VERSION) ||
        (rec->size != BOOT_META_RECORD_SIZE))
    {
        return false;
    }
    if ((rec->slot[0U].state > (uint8_t)BOOT_META_STATE_BAD) ||
        (rec->slot[1U].state > (uint8_t)BOOT_META_STATE_BAD))
    {
        /* state 越界的记录即使 CRC 碰巧能算出来也不可信：只可能是
         * 半编程态或版本错配，整份作废比猜测语义安全。 */
        return false;
    }
    crc = crc32_calc((const uint8_t *)rec, BOOT_META_CRC_SPAN);
    return crc == rec->crc;
}

/** @brief 用当前字段重算 CRC 并回填（提交前调用）。 */
static void record_seal(boot_meta_t *rec)
{
    rec->magic = BOOT_META_MAGIC;
    rec->format_version = BOOT_META_FORMAT_VERSION;
    rec->size = BOOT_META_RECORD_SIZE;
    rec->crc = crc32_calc((const uint8_t *)rec, BOOT_META_CRC_SPAN);
}

/**
 * @brief 读一个副本并判有效性；无效时把缓冲清零，避免调用方误用脏数据。
 * @return true 该副本有效。
 */
static bool read_copy(uint8_t index, boot_meta_t *buf, const boot_meta_io_t *io)
{
    bool ok = io->read(io->copy_addr[index], buf, BOOT_META_RECORD_SIZE);

    if (!ok || !record_valid(buf))
    {
        meta_memset(buf, 0U, sizeof(boot_meta_t));
        return false;
    }
    return true;
}

/* ================================================================
 * 3 加载与提交
 * ================================================================ */

bool boot_meta_load(boot_meta_t *out, const boot_meta_io_t *io)
{
    boot_meta_t copies[2];
    bool valid[2];
    uint8_t winner;
    uint8_t i;

    valid[0U] = read_copy(0U, &copies[0U], io);
    valid[1U] = read_copy(1U, &copies[1U], io);

    if (!valid[0U] && !valid[1U])
    {
        return false;
    }

    /* 取 seq 最大者；seq 相同取副本 0。取大者胜意味着"哪怕一边是上一代
     * 记录、另一边刚提交成功"，读侧都会收敛到最新状态，无须额外标志。 */
    winner = 0U;
    for (i = 1U; i < BOOT_META_SLOT_COUNT; i++)
    {
        if (valid[i] && (!valid[winner] || (copies[i].seq > copies[winner].seq)))
        {
            winner = i;
        }
    }
    meta_memcpy(out, &copies[winner], sizeof(boot_meta_t));
    return true;
}

bool boot_meta_commit(const boot_meta_t *in, boot_meta_t *out, const boot_meta_io_t *io)
{
    boot_meta_t copies[2];
    boot_meta_t authority;
    boot_meta_t staged;
    boot_meta_t verify;
    bool valid[2];
    bool have_authority;
    uint8_t winner;
    uint8_t target;
    uint32_t next_seq;
    uint8_t i;

    /* 先读双副本确定权威副本；读失败按"该副本无效"处理——
     * 写侧宁可多擦一次，也不能把权威副本当靶子。 */
    valid[0U] = read_copy(0U, &copies[0U], io);
    valid[1U] = read_copy(1U, &copies[1U], io);

    winner = 0U;
    for (i = 1U; i < BOOT_META_SLOT_COUNT; i++)
    {
        if (valid[i] && (!valid[winner] || (copies[i].seq > copies[winner].seq)))
        {
            winner = i;
        }
    }
    have_authority = valid[winner];
    if (have_authority)
    {
        authority = copies[winner];
        target = (uint8_t)(winner ^ 1U);          /* 写非权威副本 */
        next_seq = authority.seq + 1UL;
    }
    else
    {
        target = 0U;                              /* 双无效：写入副本 0 起步 */
        next_seq = 0UL;
    }

    /* 组装新记录：业务字段来自 in，seq 由本函数统一推进。 */
    staged = *in;
    staged.seq = next_seq;
    record_seal(&staged);

    if (!io->erase(io->copy_addr[target]))
    {
        return false;
    }
    if (!io->program(io->copy_addr[target], (const uint8_t *)&staged, BOOT_META_RECORD_SIZE))
    {
        return false;
    }
    /* 回读比对：编程接口"返回 true 但内容没落盘"并非不可想象
     * （EEE 后台搬移、地址线故障），比对是把最后一道闸留在自己手里。 */
    if (!io->read(io->copy_addr[target], &verify, BOOT_META_RECORD_SIZE))
    {
        return false;
    }
    if (!meta_memeq(&verify, &staged, BOOT_META_RECORD_SIZE))
    {
        return false;
    }

    meta_memcpy(out, &staged, sizeof(boot_meta_t));
    return true;
}

/* ================================================================
 * 4 状态操作
 * ================================================================ */

bool boot_meta_set_slot_state(const boot_meta_t *cur, uint8_t slot,
                              boot_meta_state_t state,
                              uint32_t image_len, uint32_t image_crc,
                              const boot_meta_io_t *io, boot_meta_t *out)
{
    boot_meta_t next;
    boot_meta_t sink;

    if ((slot >= BOOT_META_SLOT_COUNT) ||
        ((state != BOOT_META_STATE_EMPTY) && (state != BOOT_META_STATE_PENDING) &&
         (state != BOOT_META_STATE_CONFIRMED) && (state != BOOT_META_STATE_BAD)))
    {
        return false;
    }

    next = *cur;
    next.slot[slot].state = (uint8_t)state;
    next.slot[slot].image_len = image_len;
    next.slot[slot].image_crc = image_crc;
    if ((state == BOOT_META_STATE_CONFIRMED) || (state == BOOT_META_STATE_PENDING))
    {
        /* 确认即清账；**新提交的 PENDING 同样从 0 起算**——否则同一槽反复刷写会
         * 沿用上一份镜像消耗掉的预算，第二次提交就可能只剩 1 次试运行机会。 */
        next.slot[slot].attempts = 0U;
    }
    /* out 允许为 NULL（调用方只关心成败、不消费新记录的场合）。 */
    return boot_meta_commit(&next, (out != NULL) ? out : &sink, io);
}

bool boot_meta_bump_attempts(const boot_meta_t *cur, uint8_t slot,
                             const boot_meta_io_t *io, boot_meta_t *out)
{
    boot_meta_t next;
    boot_meta_t sink;

    if ((slot >= BOOT_META_SLOT_COUNT) ||
        (cur->slot[slot].state != (uint8_t)BOOT_META_STATE_PENDING))
    {
        return false;
    }
    if (cur->slot[slot].attempts == 0xFFU)
    {
        return false;                             /* 计满即拒绝，防回绕 */
    }

    next = *cur;
    next.slot[slot].attempts = (uint8_t)(next.slot[slot].attempts + 1U);
    return boot_meta_commit(&next, (out != NULL) ? out : &sink, io);
}

bool boot_meta_set_preferred(const boot_meta_t *cur, uint8_t slot,
                             const boot_meta_io_t *io, boot_meta_t *out)
{
    boot_meta_t next;
    boot_meta_t sink;

    next = *cur;
    next.preferred = (slot < BOOT_META_SLOT_COUNT) ? slot : 0xFFU;
    return boot_meta_commit(&next, (out != NULL) ? out : &sink, io);
}
