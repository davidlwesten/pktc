/* Generated from ntp.pkt -- do not edit.
 *
 * The layer under ntp_gen.c: decoding, with views as offsets into the
 * buffer rather than pointers, and the write cursor. It is not a stable API
 * and may change in any pktc release. A BPF program can include it directly:
 * built for BPF, every read and write is masked to NTP_CAP, a power of
 * two the program may define first (default 2048). The buffer must hold
 * NTP_CAP bytes, and longer messages are rejected, as are lists of more
 * than NTP_LIST_MAX elements (default 32), which keeps each loop within
 * what the verifier explores.
 */
#ifndef NTP_CORE_H
#define NTP_CORE_H

#include "ntp_gen.h"

/* Identifies this header, for schemas that extend this one. */
constexpr uint64_t NTP_SCHEMA_HASH = 0x5e95dc90e3ebd818;

#ifdef __bpf__
#ifndef NTP_CAP
#define NTP_CAP 2048
#endif
static_assert((NTP_CAP & (NTP_CAP - 1)) == 0,
              "NTP_CAP must be a power of two");
#ifndef NTP_LIST_MAX
#define NTP_LIST_MAX 32
#endif
#define NTP_INLINE static inline __attribute__((always_inline))
#define NTP_AT(off) ((off) & (NTP_CAP - 1))
/* Whether *n is nonzero. The empty asm hides *n from the compiler, which
 * could otherwise prove the loop ends on its own and drop the count, leaving
 * the verifier a loop it cannot bound. It is libbpf's barrier_var(). */
NTP_INLINE bool ntp_more(size_t *n) {
    __asm__ volatile("" : "+r"(*n));
    return *n != 0;
}

#define NTP_REPEAT(n) \
    for (size_t ntp_n_ = (n) < NTP_LIST_MAX ? (n) : NTP_LIST_MAX; \
         ntp_more(&ntp_n_); ntp_n_--)
#else
#include <string.h>

#define NTP_INLINE static inline
#define NTP_AT(off) (off)
#define NTP_REPEAT(n) \
    for (size_t ntp_n_ = (n); ntp_n_ != 0; ntp_n_--)
#endif

/* ---- wire primitives ---------------------------------------------------- */

/* Read cursor over buf[off, end). Every read checks bounds first. */
struct ntp_rd {
    const uint8_t *buf;
    size_t off;
    size_t end;
};

/* Write cursor over buf[off, end). Every write checks bounds first. */
struct ntp_wr {
    uint8_t *buf;
    size_t off;
    size_t end;
};

/* A view decoded from buf, as an offset into it and a length. */
struct ntp_span {
    size_t off;
    size_t len;
};

/* A field being written in place, between its _begin and _end: its contents
 * start at start, and its length, if it has one, goes at length_at. */
struct ntp_mark {
    size_t start;
    size_t length_at;
};

NTP_INLINE size_t ntp_rd_left(const struct ntp_rd *r) {
    return r->end - r->off;
}

/* The byte i past the cursor; callers check bounds first. */
NTP_INLINE uint8_t ntp_rd_at(const struct ntp_rd *r, size_t i) {
    return r->buf[NTP_AT(r->off + i)];
}

NTP_INLINE bool ntp_rd_u8(struct ntp_rd *r, uint8_t *v) {
    if (ntp_rd_left(r) < 1)
        return false;
    *v = ntp_rd_at(r, 0);
    r->off += 1;
    return true;
}

NTP_INLINE bool ntp_rd_u16(struct ntp_rd *r, uint16_t *v) {
    if (ntp_rd_left(r) < 2)
        return false;
    *v = (uint16_t)((uint16_t)ntp_rd_at(r, 0) << 8 | ntp_rd_at(r, 1));
    r->off += 2;
    return true;
}

NTP_INLINE bool ntp_rd_u32(struct ntp_rd *r, uint32_t *v) {
    if (ntp_rd_left(r) < 4)
        return false;
    *v = (uint32_t)ntp_rd_at(r, 0) << 24 | (uint32_t)ntp_rd_at(r, 1) << 16
       | (uint32_t)ntp_rd_at(r, 2) << 8 | ntp_rd_at(r, 3);
    r->off += 4;
    return true;
}

NTP_INLINE bool ntp_rd_skip(struct ntp_rd *r, size_t n) {
    if (ntp_rd_left(r) < n)
        return false;
    r->off += n;
    return true;
}

NTP_INLINE bool ntp_rd_raw(struct ntp_rd *r, uint8_t *dst, size_t n) {
    if (ntp_rd_left(r) < n)
        return false;
    for (size_t i = 0; i < n; i++)
        dst[i] = ntp_rd_at(r, i);
    r->off += n;
    return true;
}

NTP_INLINE bool ntp_rd_rest(struct ntp_rd *r, struct ntp_span *v) {
    v->off = r->off;
    v->len = ntp_rd_left(r);
    r->off = r->end;
    return true;
}

NTP_INLINE bool ntp_rd_bytes(struct ntp_rd *r, struct ntp_span *v,
                             size_t n) {
    if (ntp_rd_left(r) < n)
        return false;
    v->off = r->off;
    v->len = n;
    r->off += n;
    return true;
}

NTP_INLINE size_t ntp_wr_left(const struct ntp_wr *w) {
    return w->end - w->off;
}

/* Where the byte i past the cursor goes; callers check bounds first. Writers
 * take the buffer and offset into locals first: a byte store could alias the
 * cursor, which would make the compiler reload it after every byte. */
NTP_INLINE uint8_t *ntp_wr_at(uint8_t *buf, size_t off, size_t i) {
    return &buf[NTP_AT(off + i)];
}

NTP_INLINE ntp_status ntp_wr_u8(struct ntp_wr *w, uint8_t v) {
    if (ntp_wr_left(w) < 1)
        return NTP_NOSPACE;
    *ntp_wr_at(w->buf, w->off, 0) = v;
    w->off += 1;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_wr_u16(struct ntp_wr *w, uint16_t v) {
    if (ntp_wr_left(w) < 2)
        return NTP_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *ntp_wr_at(buf, off, 0) = (uint8_t)(v >> 8);
    *ntp_wr_at(buf, off, 1) = (uint8_t)v;
    w->off = off + 2;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_wr_u32(struct ntp_wr *w, uint32_t v) {
    if (ntp_wr_left(w) < 4)
        return NTP_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *ntp_wr_at(buf, off, 0) = (uint8_t)(v >> 24);
    *ntp_wr_at(buf, off, 1) = (uint8_t)(v >> 16);
    *ntp_wr_at(buf, off, 2) = (uint8_t)(v >> 8);
    *ntp_wr_at(buf, off, 3) = (uint8_t)v;
    w->off = off + 4;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_wr_raw(struct ntp_wr *w,
                                  const void *restrict src, size_t n) {
    if (ntp_wr_left(w) < n)
        return NTP_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *ntp_wr_at(buf, off, i) = ((const uint8_t *)src)[i];
#else
    if (n != 0)
        memcpy(w->buf + w->off, src, n);
#endif
    w->off += n;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_wr_zero(struct ntp_wr *w, size_t n) {
    if (ntp_wr_left(w) < n)
        return NTP_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *ntp_wr_at(buf, off, i) = 0;
#else
    if (n != 0)
        memset(w->buf + w->off, 0, n);
#endif
    w->off += n;
    return NTP_OK;
}

/* Sets the n bytes at at to v, big-endian: fills in a length field that was
 * written as zero. */
NTP_INLINE void ntp_wr_put(struct ntp_wr *w, size_t at, uint32_t v,
                           size_t n) {
    uint8_t *buf = w->buf;
    for (size_t i = 0; i < n; i++)
        *ntp_wr_at(buf, at, i) = (uint8_t)(v >> 8 * (n - 1 - i));
}

/* The low `bits` bits of v as a two's complement integer. */
NTP_INLINE int32_t ntp_sext(uint32_t v, unsigned bits) {
    uint32_t sign = (uint32_t)1 << (bits - 1);
    uint32_t mask = sign * 2 - 1;  /* wraps to all ones for 32 bits */
    return (v & sign) != 0 ? -(int32_t)(~v & mask) - 1 : (int32_t)(v & mask);
}

/* Zero bytes that pad n bytes to a multiple of align. */
NTP_INLINE size_t ntp_pad_len(size_t n, size_t align) {
    return (align - n % align) % align;
}

#define NTP_CHECK(cond) \
    do { \
        if (!(cond)) \
            return false; \
    } while (0)

#define NTP_TRY(expr) \
    do { \
        ntp_status st_ = (expr); \
        if (st_ != NTP_OK) \
            return st_; \
    } while (0)

/* ---- struct Short ------------------------------------------------------- */

NTP_INLINE bool ntp_short_read(struct ntp_rd *r, struct ntp_short *out) {
    NTP_CHECK(ntp_rd_u16(r, &out->seconds));
    return ntp_rd_u16(r, &out->fraction);
}

NTP_INLINE ntp_status ntp_short_write(struct ntp_wr *w,
                                      const struct ntp_short *in) {
    NTP_TRY(ntp_wr_u16(w, in->seconds));
    return ntp_wr_u16(w, in->fraction);
}

/* ---- struct Timestamp --------------------------------------------------- */

NTP_INLINE bool ntp_timestamp_read(struct ntp_rd *r,
                                   struct ntp_timestamp *out) {
    NTP_CHECK(ntp_rd_u32(r, &out->seconds));
    return ntp_rd_u32(r, &out->fraction);
}

NTP_INLINE ntp_status ntp_timestamp_write(struct ntp_wr *w,
                                          const struct ntp_timestamp *in) {
    NTP_TRY(ntp_wr_u32(w, in->seconds));
    return ntp_wr_u32(w, in->fraction);
}

/* ---- struct Time -------------------------------------------------------- */

/* Time with offsets into the decoded buffer for views. */
struct ntp_time_core {
    uint8_t stratum;
    int8_t poll;
    int8_t precision;
    struct ntp_short root_delay;
    struct ntp_short root_dispersion;
    uint8_t reference_id[4];
    struct ntp_timestamp reference;
    struct ntp_timestamp origin;
    struct ntp_timestamp receive;
    struct ntp_timestamp transmit;
    struct ntp_span extensions;
};

NTP_INLINE bool ntp_time_read(struct ntp_rd *r, struct ntp_time_core *out) {
    NTP_CHECK(ntp_rd_u8(r, &out->stratum));
    uint8_t bits1;
    NTP_CHECK(ntp_rd_u8(r, &bits1));
    out->poll = (int8_t)ntp_sext(bits1, 8);
    uint8_t bits2;
    NTP_CHECK(ntp_rd_u8(r, &bits2));
    out->precision = (int8_t)ntp_sext(bits2, 8);
    NTP_CHECK(ntp_short_read(r, &out->root_delay));
    NTP_CHECK(ntp_short_read(r, &out->root_dispersion));
    NTP_CHECK(ntp_rd_raw(r, out->reference_id, 4));
    NTP_CHECK(ntp_timestamp_read(r, &out->reference));
    NTP_CHECK(ntp_timestamp_read(r, &out->origin));
    NTP_CHECK(ntp_timestamp_read(r, &out->receive));
    NTP_CHECK(ntp_timestamp_read(r, &out->transmit));
    return ntp_rd_rest(r, &out->extensions);
}

NTP_INLINE ntp_status ntp_time_extensions_begin(struct ntp_wr *w,
                                                const struct ntp_time *in,
                                                struct ntp_mark *mark) {
    NTP_TRY(ntp_wr_u8(w, in->stratum));
    NTP_TRY(ntp_wr_u8(w, (uint8_t)in->poll));
    NTP_TRY(ntp_wr_u8(w, (uint8_t)in->precision));
    NTP_TRY(ntp_short_write(w, &in->root_delay));
    NTP_TRY(ntp_short_write(w, &in->root_dispersion));
    NTP_TRY(ntp_wr_raw(w, in->reference_id, 4));
    NTP_TRY(ntp_timestamp_write(w, &in->reference));
    NTP_TRY(ntp_timestamp_write(w, &in->origin));
    NTP_TRY(ntp_timestamp_write(w, &in->receive));
    NTP_TRY(ntp_timestamp_write(w, &in->transmit));
    mark->start = w->off;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_time_extensions_end(struct ntp_wr *w,
                                              const struct ntp_time *in,
                                              struct ntp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return NTP_OK;
}

/* ---- struct Control ----------------------------------------------------- */

/* Control with offsets into the decoded buffer for views. */
struct ntp_control_core {
    uint8_t response;
    uint8_t error;
    uint8_t more;
    enum ntp_control_op opcode;
    uint16_t sequence;
    uint16_t status;
    uint16_t association_id;
    uint16_t offset;
    struct ntp_span data;
    struct ntp_span authenticator;
};

NTP_INLINE bool ntp_control_read(struct ntp_rd *r,
                                 struct ntp_control_core *out) {
    uint8_t bits0;
    NTP_CHECK(ntp_rd_u8(r, &bits0));
    out->response = (uint8_t)(bits0 >> 7);
    out->error = (uint8_t)((bits0 >> 6) & 0x1);
    out->more = (uint8_t)((bits0 >> 5) & 0x1);
    out->opcode = (enum ntp_control_op)(bits0 & 0x1f);
    NTP_CHECK(ntp_rd_u16(r, &out->sequence));
    NTP_CHECK(ntp_rd_u16(r, &out->status));
    NTP_CHECK(ntp_rd_u16(r, &out->association_id));
    NTP_CHECK(ntp_rd_u16(r, &out->offset));
    uint16_t data_len;
    NTP_CHECK(ntp_rd_u16(r, &data_len));
    NTP_CHECK(ntp_rd_bytes(r, &out->data, data_len));
    NTP_CHECK(ntp_rd_skip(r, ntp_pad_len(data_len, 4)));
    return ntp_rd_rest(r, &out->authenticator);
}

NTP_INLINE ntp_status ntp_control_data_begin(struct ntp_wr *w,
                                             const struct ntp_control *in,
                                             struct ntp_mark *mark) {
    if (in->response > 0x1)
        return NTP_INVALID;
    if (in->error > 0x1)
        return NTP_INVALID;
    if (in->more > 0x1)
        return NTP_INVALID;
    if (in->opcode > 0x1f)
        return NTP_INVALID;
    NTP_TRY(ntp_wr_u8(w, (uint8_t)(((uint8_t)in->response << 7) |
                                   ((uint8_t)in->error << 6) |
                                   ((uint8_t)in->more << 5) | in->opcode)));
    NTP_TRY(ntp_wr_u16(w, in->sequence));
    NTP_TRY(ntp_wr_u16(w, in->status));
    NTP_TRY(ntp_wr_u16(w, in->association_id));
    NTP_TRY(ntp_wr_u16(w, in->offset));
    mark->length_at = w->off;
    NTP_TRY(ntp_wr_zero(w, 2));
    mark->start = w->off;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_control_data_end(struct ntp_wr *w,
                                           const struct ntp_control *in,
                                           struct ntp_mark *mark) {
    (void)in;
    size_t len = w->off - mark->start;
    if (len > 0xffff)
        return NTP_INVALID;
    ntp_wr_put(w, mark->length_at, (uint32_t)len, 2);
    NTP_TRY(ntp_wr_zero(w, ntp_pad_len(len, 4)));
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_control_authenticator_begin(
    struct ntp_wr *w, const struct ntp_control *in, struct ntp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_control_authenticator_end(
    struct ntp_wr *w, const struct ntp_control *in, struct ntp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return NTP_OK;
}

/* ---- message Packet ----------------------------------------------------- */

/* Packet with offsets into the decoded buffer for views. */
struct ntp_packet_core {
    enum ntp_leap leap;
    uint8_t version;
    enum ntp_mode mode;  /* selects body */
    union {
        struct ntp_time_core    time;     /* SYMMETRIC_ACTIVE,
                                             SYMMETRIC_PASSIVE, CLIENT, SERVER,
                                             BROADCAST */
        struct ntp_control_core control;  /* CONTROL */
        struct ntp_span         unknown;  /* any other value */
    } body;
};

NTP_INLINE bool ntp_packet_body_read(struct ntp_rd *r,
                                     struct ntp_packet_core *out) {
    switch (out->mode) {
    case NTP_MODE_SYMMETRIC_ACTIVE:
    case NTP_MODE_SYMMETRIC_PASSIVE:
    case NTP_MODE_CLIENT:
    case NTP_MODE_SERVER:
    case NTP_MODE_BROADCAST:
        return ntp_time_read(r, &out->body.time);
    case NTP_MODE_CONTROL:
        return ntp_control_read(r, &out->body.control);
    default:
        return ntp_rd_rest(r, &out->body.unknown);
    }
}

NTP_INLINE bool ntp_packet_read(struct ntp_rd *r,
                                struct ntp_packet_core *out) {
    uint8_t bits0;
    NTP_CHECK(ntp_rd_u8(r, &bits0));
    out->leap = (enum ntp_leap)(bits0 >> 6);
    out->version = (uint8_t)((bits0 >> 3) & 0x7);
    out->mode = (enum ntp_mode)(bits0 & 0x7);
    return ntp_packet_body_read(r, out);
}

/* Decode one Packet; views in *out are offsets into buf. */
NTP_INLINE ntp_status ntp_packet_core_decode(struct ntp_packet_core *out,
                                             const uint8_t *buf, size_t len) {
#ifdef __bpf__
    if (len > NTP_CAP)
        return NTP_INVALID;
#endif
    struct ntp_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!ntp_packet_read(&r, out) || r.off != r.end)
        return NTP_INVALID;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_packet_body_begin(struct ntp_wr *w,
                                            const struct ntp_packet *in,
                                            struct ntp_mark *mark) {
    if (in->leap > 0x3)
        return NTP_INVALID;
    if (in->version > 0x7)
        return NTP_INVALID;
    if (in->mode > 0x7)
        return NTP_INVALID;
    NTP_TRY(ntp_wr_u8(w, (uint8_t)(((uint8_t)in->leap << 6) |
                                   ((uint8_t)in->version << 3) | in->mode)));
    mark->start = w->off;
    return NTP_OK;
}

NTP_INLINE ntp_status ntp_packet_body_end(struct ntp_wr *w,
                                          const struct ntp_packet *in,
                                          struct ntp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return NTP_OK;
}

#endif
