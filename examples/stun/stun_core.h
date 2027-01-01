/* Generated from stun.pkt -- do not edit.
 *
 * The layer under stun_gen.c: decoding, with views as offsets into the
 * buffer rather than pointers, and the write cursor. It is not a stable API
 * and may change in any pktc release. A BPF program can include it directly:
 * built for BPF, every read and write is masked to STUN_CAP, a power of
 * two the program may define first (default 2048). The buffer must hold
 * STUN_CAP bytes, and longer messages are rejected, as are lists of more
 * than STUN_LIST_MAX elements (default 32), which keeps each loop within
 * what the verifier explores.
 */
#ifndef STUN_CORE_H
#define STUN_CORE_H

#include "stun_gen.h"

/* Identifies this header, for schemas that extend this one. */
constexpr uint64_t STUN_SCHEMA_HASH = 0x7abbcaf491895ddc;

#ifdef __bpf__
#ifndef STUN_CAP
#define STUN_CAP 2048
#endif
static_assert((STUN_CAP & (STUN_CAP - 1)) == 0,
              "STUN_CAP must be a power of two");
#ifndef STUN_LIST_MAX
#define STUN_LIST_MAX 32
#endif
#define STUN_INLINE static inline __attribute__((always_inline))
#define STUN_AT(off) ((off) & (STUN_CAP - 1))
/* Whether *n is nonzero. The empty asm hides *n from the compiler, which
 * could otherwise prove the loop ends on its own and drop the count, leaving
 * the verifier a loop it cannot bound. It is libbpf's barrier_var(). */
STUN_INLINE bool stun_more(size_t *n) {
    __asm__ volatile("" : "+r"(*n));
    return *n != 0;
}

#define STUN_REPEAT(n) \
    for (size_t stun_n_ = (n) < STUN_LIST_MAX ? (n) : STUN_LIST_MAX; \
         stun_more(&stun_n_); stun_n_--)
#else
#include <string.h>

#define STUN_INLINE static inline
#define STUN_AT(off) (off)
#define STUN_REPEAT(n) \
    for (size_t stun_n_ = (n); stun_n_ != 0; stun_n_--)
#endif

/* ---- wire primitives ---------------------------------------------------- */

/* Read cursor over buf[off, end). Every read checks bounds first. */
struct stun_rd {
    const uint8_t *buf;
    size_t off;
    size_t end;
};

/* Write cursor over buf[off, end). Every write checks bounds first. */
struct stun_wr {
    uint8_t *buf;
    size_t off;
    size_t end;
};

/* A view decoded from buf, as an offset into it and a length. */
struct stun_span {
    size_t off;
    size_t len;
};

/* A field being written in place, between its _begin and _end: its contents
 * start at start, and its length, if it has one, goes at length_at. */
struct stun_mark {
    size_t start;
    size_t length_at;
};

STUN_INLINE size_t stun_rd_left(const struct stun_rd *r) {
    return r->end - r->off;
}

/* The byte i past the cursor; callers check bounds first. */
STUN_INLINE uint8_t stun_rd_at(const struct stun_rd *r, size_t i) {
    return r->buf[STUN_AT(r->off + i)];
}

STUN_INLINE bool stun_rd_u8(struct stun_rd *r, uint8_t *v) {
    if (stun_rd_left(r) < 1)
        return false;
    *v = stun_rd_at(r, 0);
    r->off += 1;
    return true;
}

STUN_INLINE bool stun_rd_u16(struct stun_rd *r, uint16_t *v) {
    if (stun_rd_left(r) < 2)
        return false;
    *v = (uint16_t)((uint16_t)stun_rd_at(r, 0) << 8 | stun_rd_at(r, 1));
    r->off += 2;
    return true;
}

STUN_INLINE bool stun_rd_u24(struct stun_rd *r, uint32_t *v) {
    if (stun_rd_left(r) < 3)
        return false;
    *v = (uint32_t)stun_rd_at(r, 0) << 16 | (uint32_t)stun_rd_at(r, 1) << 8
       | stun_rd_at(r, 2);
    r->off += 3;
    return true;
}

STUN_INLINE bool stun_rd_u32(struct stun_rd *r, uint32_t *v) {
    if (stun_rd_left(r) < 4)
        return false;
    *v = (uint32_t)stun_rd_at(r, 0) << 24 | (uint32_t)stun_rd_at(r, 1) << 16
       | (uint32_t)stun_rd_at(r, 2) << 8 | stun_rd_at(r, 3);
    r->off += 4;
    return true;
}

STUN_INLINE bool stun_rd_skip(struct stun_rd *r, size_t n) {
    if (stun_rd_left(r) < n)
        return false;
    r->off += n;
    return true;
}

STUN_INLINE bool stun_rd_raw(struct stun_rd *r, uint8_t *dst, size_t n) {
    if (stun_rd_left(r) < n)
        return false;
    for (size_t i = 0; i < n; i++)
        dst[i] = stun_rd_at(r, i);
    r->off += n;
    return true;
}

/* Splits the next n bytes off r into sub. */
STUN_INLINE bool stun_rd_sub(struct stun_rd *r, struct stun_rd *sub,
                           size_t n) {
    if (stun_rd_left(r) < n)
        return false;
    sub->buf = r->buf;
    sub->off = r->off;
    sub->end = r->off + n;
    r->off += n;
    return true;
}

STUN_INLINE bool stun_rd_rest(struct stun_rd *r, struct stun_span *v) {
    v->off = r->off;
    v->len = stun_rd_left(r);
    r->off = r->end;
    return true;
}

STUN_INLINE bool stun_rd_bytes(struct stun_rd *r, struct stun_span *v,
                             size_t n) {
    if (stun_rd_left(r) < n)
        return false;
    v->off = r->off;
    v->len = n;
    r->off += n;
    return true;
}

STUN_INLINE size_t stun_wr_left(const struct stun_wr *w) {
    return w->end - w->off;
}

/* Where the byte i past the cursor goes; callers check bounds first. Writers
 * take the buffer and offset into locals first: a byte store could alias the
 * cursor, which would make the compiler reload it after every byte. */
STUN_INLINE uint8_t *stun_wr_at(uint8_t *buf, size_t off, size_t i) {
    return &buf[STUN_AT(off + i)];
}

STUN_INLINE stun_status stun_wr_u8(struct stun_wr *w, uint8_t v) {
    if (stun_wr_left(w) < 1)
        return STUN_NOSPACE;
    *stun_wr_at(w->buf, w->off, 0) = v;
    w->off += 1;
    return STUN_OK;
}

STUN_INLINE stun_status stun_wr_u16(struct stun_wr *w, uint16_t v) {
    if (stun_wr_left(w) < 2)
        return STUN_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *stun_wr_at(buf, off, 0) = (uint8_t)(v >> 8);
    *stun_wr_at(buf, off, 1) = (uint8_t)v;
    w->off = off + 2;
    return STUN_OK;
}

STUN_INLINE stun_status stun_wr_u24(struct stun_wr *w, uint32_t v) {
    if (stun_wr_left(w) < 3)
        return STUN_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *stun_wr_at(buf, off, 0) = (uint8_t)(v >> 16);
    *stun_wr_at(buf, off, 1) = (uint8_t)(v >> 8);
    *stun_wr_at(buf, off, 2) = (uint8_t)v;
    w->off = off + 3;
    return STUN_OK;
}

STUN_INLINE stun_status stun_wr_u32(struct stun_wr *w, uint32_t v) {
    if (stun_wr_left(w) < 4)
        return STUN_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *stun_wr_at(buf, off, 0) = (uint8_t)(v >> 24);
    *stun_wr_at(buf, off, 1) = (uint8_t)(v >> 16);
    *stun_wr_at(buf, off, 2) = (uint8_t)(v >> 8);
    *stun_wr_at(buf, off, 3) = (uint8_t)v;
    w->off = off + 4;
    return STUN_OK;
}

STUN_INLINE stun_status stun_wr_raw(struct stun_wr *w,
                                  const void *restrict src, size_t n) {
    if (stun_wr_left(w) < n)
        return STUN_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *stun_wr_at(buf, off, i) = ((const uint8_t *)src)[i];
#else
    if (n != 0)
        memcpy(w->buf + w->off, src, n);
#endif
    w->off += n;
    return STUN_OK;
}

STUN_INLINE stun_status stun_wr_zero(struct stun_wr *w, size_t n) {
    if (stun_wr_left(w) < n)
        return STUN_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *stun_wr_at(buf, off, i) = 0;
#else
    if (n != 0)
        memset(w->buf + w->off, 0, n);
#endif
    w->off += n;
    return STUN_OK;
}

/* Sets the n bytes at at to v, big-endian: fills in a length field that was
 * written as zero. */
STUN_INLINE void stun_wr_put(struct stun_wr *w, size_t at, uint32_t v,
                           size_t n) {
    uint8_t *buf = w->buf;
    for (size_t i = 0; i < n; i++)
        *stun_wr_at(buf, at, i) = (uint8_t)(v >> 8 * (n - 1 - i));
}

/* Zero bytes that pad n bytes to a multiple of align. */
STUN_INLINE size_t stun_pad_len(size_t n, size_t align) {
    return (align - n % align) % align;
}

#define STUN_CHECK(cond) \
    do { \
        if (!(cond)) \
            return false; \
    } while (0)

#define STUN_TRY(expr) \
    do { \
        stun_status st_ = (expr); \
        if (st_ != STUN_OK) \
            return st_; \
    } while (0)

/* ---- struct Attribute --------------------------------------------------- */

/* Attribute with offsets into the decoded buffer for views. */
struct stun_attribute_core {
    enum stun_attribute_type type;
    struct stun_span value;
};

STUN_INLINE bool stun_attribute_read(struct stun_rd *r,
                                     struct stun_attribute_core *out) {
    STUN_CHECK(stun_rd_u16(r, &out->type));
    uint16_t value_len;
    STUN_CHECK(stun_rd_u16(r, &value_len));
    STUN_CHECK(stun_rd_bytes(r, &out->value, value_len));
    return stun_rd_skip(r, stun_pad_len(value_len, 4));
}

STUN_INLINE stun_status stun_attribute_value_begin(
    struct stun_wr *w, const struct stun_attribute *in,
    struct stun_mark *mark) {
    STUN_TRY(stun_wr_u16(w, in->type));
    mark->length_at = w->off;
    STUN_TRY(stun_wr_zero(w, 2));
    mark->start = w->off;
    return STUN_OK;
}

STUN_INLINE stun_status stun_attribute_value_end(
    struct stun_wr *w, const struct stun_attribute *in,
    struct stun_mark *mark) {
    (void)in;
    size_t len = w->off - mark->start;
    if (len > 0xffff)
        return STUN_INVALID;
    stun_wr_put(w, mark->length_at, (uint32_t)len, 2);
    STUN_TRY(stun_wr_zero(w, stun_pad_len(len, 4)));
    return STUN_OK;
}

/* ---- Attribute[..] ------------------------------------------------------ */

/* Consumes the rest of r. Fails unless it is a whole number of Attributes. */
STUN_INLINE bool stun_attribute_list_read(struct stun_rd *r,
                                          struct stun_span *out) {
    size_t start = r->off;
    struct stun_attribute_core tmp;
    /* Each Attribute takes at least 4 bytes, which bounds the loop. */
    STUN_REPEAT(stun_rd_left(r) / 4) {
        if (r->off == r->end)
            break;
        STUN_CHECK(stun_attribute_read(r, &tmp));
    }
    out->off = start;
    out->len = r->off - start;
    return r->off == r->end;
}

/* ---- message Message ---------------------------------------------------- */

/* Message with offsets into the decoded buffer for views. */
struct stun_message_core {
    enum stun_type type;
    uint8_t transaction_id[12];
    struct stun_span attributes;
};

STUN_INLINE bool stun_message_read(struct stun_rd *r,
                                   struct stun_message_core *out) {
    uint16_t bits0;
    STUN_CHECK(stun_rd_u16(r, &bits0));
    STUN_CHECK((bits0 >> 14) == 0);
    out->type = (enum stun_type)(bits0 & 0x3fff);
    uint16_t attributes_len;
    STUN_CHECK(stun_rd_u16(r, &attributes_len));
    uint32_t bits2;
    STUN_CHECK(stun_rd_u32(r, &bits2));
    STUN_CHECK(bits2 == 0x2112a442);
    STUN_CHECK(stun_rd_raw(r, out->transaction_id, 12));
    struct stun_rd attributes_r;
    STUN_CHECK(stun_rd_sub(r, &attributes_r, attributes_len));
    return stun_attribute_list_read(&attributes_r, &out->attributes);
}

/* Decode one Message; views in *out are offsets into buf. */
STUN_INLINE stun_status stun_message_core_decode(struct stun_message_core *out,
                                                 const uint8_t *buf,
                                                 size_t len) {
#ifdef __bpf__
    if (len > STUN_CAP)
        return STUN_INVALID;
#endif
    struct stun_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!stun_message_read(&r, out) || r.off != r.end)
        return STUN_INVALID;
    return STUN_OK;
}

STUN_INLINE stun_status stun_message_attributes_begin(
    struct stun_wr *w, const struct stun_message *in, struct stun_mark *mark) {
    if (in->type > 0x3fff)
        return STUN_INVALID;
    STUN_TRY(stun_wr_u16(w, (uint16_t)(in->type)));
    mark->length_at = w->off;
    STUN_TRY(stun_wr_zero(w, 2));
    STUN_TRY(stun_wr_u32(w, (uint32_t)(0x2112a442)));
    STUN_TRY(stun_wr_raw(w, in->transaction_id, 12));
    mark->start = w->off;
    return STUN_OK;
}

STUN_INLINE stun_status stun_message_attributes_end(
    struct stun_wr *w, const struct stun_message *in, struct stun_mark *mark) {
    (void)in;
    size_t len = w->off - mark->start;
    if (len > 0xffff)
        return STUN_INVALID;
    stun_wr_put(w, mark->length_at, (uint32_t)len, 2);
    return STUN_OK;
}

/* ---- struct Ipv4 -------------------------------------------------------- */

STUN_INLINE bool stun_ipv4_read(struct stun_rd *r, struct stun_ipv4 *out) {
    return stun_rd_raw(r, out->addr, 4);
}

STUN_INLINE stun_status stun_ipv4_write(struct stun_wr *w,
                                        const struct stun_ipv4 *in) {
    return stun_wr_raw(w, in->addr, 4);
}

/* ---- struct Ipv6 -------------------------------------------------------- */

STUN_INLINE bool stun_ipv6_read(struct stun_rd *r, struct stun_ipv6 *out) {
    return stun_rd_raw(r, out->addr, 16);
}

STUN_INLINE stun_status stun_ipv6_write(struct stun_wr *w,
                                        const struct stun_ipv6 *in) {
    return stun_wr_raw(w, in->addr, 16);
}

/* ---- message Address ---------------------------------------------------- */

STUN_INLINE bool stun_address_address_read(struct stun_rd *r,
                                           struct stun_address *out) {
    switch (out->family) {
    case STUN_FAMILY_IPV4:
        return stun_ipv4_read(r, &out->address.ipv4);
    case STUN_FAMILY_IPV6:
        return stun_ipv6_read(r, &out->address.ipv6);
    default:
        return false; /* unknown tag */
    }
}

STUN_INLINE bool stun_address_read(struct stun_rd *r,
                                   struct stun_address *out) {
    STUN_CHECK(stun_rd_skip(r, 1));
    STUN_CHECK(stun_rd_u8(r, &out->family));
    STUN_CHECK(stun_rd_u16(r, &out->port));
    return stun_address_address_read(r, out);
}

/* Decode one Address; views in *out are offsets into buf. */
STUN_INLINE stun_status stun_address_core_decode(struct stun_address *out,
                                                 const uint8_t *buf,
                                                 size_t len) {
#ifdef __bpf__
    if (len > STUN_CAP)
        return STUN_INVALID;
#endif
    struct stun_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!stun_address_read(&r, out) || r.off != r.end)
        return STUN_INVALID;
    return STUN_OK;
}

STUN_INLINE stun_status stun_address_address_write(
    struct stun_wr *w, const struct stun_address *in) {
    switch (in->family) {
    case STUN_FAMILY_IPV4:
        return stun_ipv4_write(w, &in->address.ipv4);
    case STUN_FAMILY_IPV6:
        return stun_ipv6_write(w, &in->address.ipv6);
    default:
        return STUN_INVALID; /* unknown tag */
    }
}

STUN_INLINE stun_status stun_address_write(struct stun_wr *w,
                                           const struct stun_address *in) {
    STUN_TRY(stun_wr_zero(w, 1));
    STUN_TRY(stun_wr_u8(w, in->family));
    STUN_TRY(stun_wr_u16(w, in->port));
    return stun_address_address_write(w, in);
}

/* ---- message ErrorCode -------------------------------------------------- */

/* ErrorCode with offsets into the decoded buffer for views. */
struct stun_error_code_core {
    uint8_t class;
    uint8_t number;
    struct stun_span reason;
};

STUN_INLINE bool stun_error_code_read(struct stun_rd *r,
                                      struct stun_error_code_core *out) {
    uint32_t bits0;
    STUN_CHECK(stun_rd_u24(r, &bits0));
    out->class = (uint8_t)(bits0 & 0x7);
    STUN_CHECK(stun_rd_u8(r, &out->number));
    return stun_rd_rest(r, &out->reason);
}

/* Decode one ErrorCode; views in *out are offsets into buf. */
STUN_INLINE stun_status stun_error_code_core_decode(
    struct stun_error_code_core *out, const uint8_t *buf, size_t len) {
#ifdef __bpf__
    if (len > STUN_CAP)
        return STUN_INVALID;
#endif
    struct stun_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!stun_error_code_read(&r, out) || r.off != r.end)
        return STUN_INVALID;
    return STUN_OK;
}

STUN_INLINE stun_status stun_error_code_reason_begin(
    struct stun_wr *w, const struct stun_error_code *in,
    struct stun_mark *mark) {
    if (in->class > 0x7)
        return STUN_INVALID;
    STUN_TRY(stun_wr_u24(w, (uint32_t)(in->class)));
    STUN_TRY(stun_wr_u8(w, in->number));
    mark->start = w->off;
    return STUN_OK;
}

STUN_INLINE stun_status stun_error_code_reason_end(
    struct stun_wr *w, const struct stun_error_code *in,
    struct stun_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return STUN_OK;
}

/* ---- message Fingerprint ------------------------------------------------ */

STUN_INLINE bool stun_fingerprint_read(struct stun_rd *r,
                                       struct stun_fingerprint *out) {
    return stun_rd_u32(r, &out->crc);
}

/* Decode one Fingerprint; views in *out are offsets into buf. */
STUN_INLINE stun_status stun_fingerprint_core_decode(
    struct stun_fingerprint *out, const uint8_t *buf, size_t len) {
#ifdef __bpf__
    if (len > STUN_CAP)
        return STUN_INVALID;
#endif
    struct stun_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!stun_fingerprint_read(&r, out) || r.off != r.end)
        return STUN_INVALID;
    return STUN_OK;
}

STUN_INLINE stun_status stun_fingerprint_write(
    struct stun_wr *w, const struct stun_fingerprint *in) {
    return stun_wr_u32(w, in->crc);
}

#endif
