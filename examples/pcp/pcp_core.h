/* Generated from pcp.pkt -- do not edit.
 *
 * The layer under pcp_gen.c: decoding, with views as offsets into the
 * buffer rather than pointers, and the write cursor. It is not a stable API
 * and may change in any pktc release. A BPF program can include it directly:
 * built for BPF, every read and write is masked to PCP_CAP, a power of
 * two the program may define first (default 2048). The buffer must hold
 * PCP_CAP bytes, and longer messages are rejected, as are lists of more
 * than PCP_LIST_MAX elements (default 32), which keeps each loop within
 * what the verifier explores.
 */
#ifndef PCP_CORE_H
#define PCP_CORE_H

#include "pcp_gen.h"

/* Identifies this header, for schemas that extend this one. */
constexpr uint64_t PCP_SCHEMA_HASH = 0xf4b20b315b281667;

#ifdef __bpf__
#ifndef PCP_CAP
#define PCP_CAP 2048
#endif
static_assert((PCP_CAP & (PCP_CAP - 1)) == 0,
              "PCP_CAP must be a power of two");
#ifndef PCP_LIST_MAX
#define PCP_LIST_MAX 32
#endif
#define PCP_INLINE static inline __attribute__((always_inline))
#define PCP_AT(off) ((off) & (PCP_CAP - 1))
/* Whether *n is nonzero. The empty asm hides *n from the compiler, which
 * could otherwise prove the loop ends on its own and drop the count, leaving
 * the verifier a loop it cannot bound. It is libbpf's barrier_var(). */
PCP_INLINE bool pcp_more(size_t *n) {
    __asm__ volatile("" : "+r"(*n));
    return *n != 0;
}

#define PCP_REPEAT(n) \
    for (size_t pcp_n_ = (n) < PCP_LIST_MAX ? (n) : PCP_LIST_MAX; \
         pcp_more(&pcp_n_); pcp_n_--)
#else
#include <string.h>

#define PCP_INLINE static inline
#define PCP_AT(off) (off)
#define PCP_REPEAT(n) \
    for (size_t pcp_n_ = (n); pcp_n_ != 0; pcp_n_--)
#endif

/* ---- wire primitives ---------------------------------------------------- */

/* Read cursor over buf[off, end). Every read checks bounds first. */
struct pcp_rd {
    const uint8_t *buf;
    size_t off;
    size_t end;
};

/* Write cursor over buf[off, end). Every write checks bounds first. */
struct pcp_wr {
    uint8_t *buf;
    size_t off;
    size_t end;
};

/* A view decoded from buf, as an offset into it and a length. */
struct pcp_span {
    size_t off;
    size_t len;
};

/* A field being written in place, between its _begin and _end: its contents
 * start at start, and its length, if it has one, goes at length_at. */
struct pcp_mark {
    size_t start;
    size_t length_at;
};

PCP_INLINE size_t pcp_rd_left(const struct pcp_rd *r) {
    return r->end - r->off;
}

/* The byte i past the cursor; callers check bounds first. */
PCP_INLINE uint8_t pcp_rd_at(const struct pcp_rd *r, size_t i) {
    return r->buf[PCP_AT(r->off + i)];
}

PCP_INLINE bool pcp_rd_u8(struct pcp_rd *r, uint8_t *v) {
    if (pcp_rd_left(r) < 1)
        return false;
    *v = pcp_rd_at(r, 0);
    r->off += 1;
    return true;
}

PCP_INLINE bool pcp_rd_u16(struct pcp_rd *r, uint16_t *v) {
    if (pcp_rd_left(r) < 2)
        return false;
    *v = (uint16_t)((uint16_t)pcp_rd_at(r, 0) << 8 | pcp_rd_at(r, 1));
    r->off += 2;
    return true;
}

PCP_INLINE bool pcp_rd_u32(struct pcp_rd *r, uint32_t *v) {
    if (pcp_rd_left(r) < 4)
        return false;
    *v = (uint32_t)pcp_rd_at(r, 0) << 24 | (uint32_t)pcp_rd_at(r, 1) << 16
       | (uint32_t)pcp_rd_at(r, 2) << 8 | pcp_rd_at(r, 3);
    r->off += 4;
    return true;
}

PCP_INLINE bool pcp_rd_skip(struct pcp_rd *r, size_t n) {
    if (pcp_rd_left(r) < n)
        return false;
    r->off += n;
    return true;
}

PCP_INLINE bool pcp_rd_raw(struct pcp_rd *r, uint8_t *dst, size_t n) {
    if (pcp_rd_left(r) < n)
        return false;
    for (size_t i = 0; i < n; i++)
        dst[i] = pcp_rd_at(r, i);
    r->off += n;
    return true;
}

PCP_INLINE bool pcp_rd_rest(struct pcp_rd *r, struct pcp_span *v) {
    v->off = r->off;
    v->len = pcp_rd_left(r);
    r->off = r->end;
    return true;
}

PCP_INLINE bool pcp_rd_bytes(struct pcp_rd *r, struct pcp_span *v,
                             size_t n) {
    if (pcp_rd_left(r) < n)
        return false;
    v->off = r->off;
    v->len = n;
    r->off += n;
    return true;
}

PCP_INLINE size_t pcp_wr_left(const struct pcp_wr *w) {
    return w->end - w->off;
}

/* Where the byte i past the cursor goes; callers check bounds first. Writers
 * take the buffer and offset into locals first: a byte store could alias the
 * cursor, which would make the compiler reload it after every byte. */
PCP_INLINE uint8_t *pcp_wr_at(uint8_t *buf, size_t off, size_t i) {
    return &buf[PCP_AT(off + i)];
}

PCP_INLINE pcp_status pcp_wr_u8(struct pcp_wr *w, uint8_t v) {
    if (pcp_wr_left(w) < 1)
        return PCP_NOSPACE;
    *pcp_wr_at(w->buf, w->off, 0) = v;
    w->off += 1;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_wr_u16(struct pcp_wr *w, uint16_t v) {
    if (pcp_wr_left(w) < 2)
        return PCP_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *pcp_wr_at(buf, off, 0) = (uint8_t)(v >> 8);
    *pcp_wr_at(buf, off, 1) = (uint8_t)v;
    w->off = off + 2;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_wr_u32(struct pcp_wr *w, uint32_t v) {
    if (pcp_wr_left(w) < 4)
        return PCP_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *pcp_wr_at(buf, off, 0) = (uint8_t)(v >> 24);
    *pcp_wr_at(buf, off, 1) = (uint8_t)(v >> 16);
    *pcp_wr_at(buf, off, 2) = (uint8_t)(v >> 8);
    *pcp_wr_at(buf, off, 3) = (uint8_t)v;
    w->off = off + 4;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_wr_raw(struct pcp_wr *w,
                                  const void *restrict src, size_t n) {
    if (pcp_wr_left(w) < n)
        return PCP_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *pcp_wr_at(buf, off, i) = ((const uint8_t *)src)[i];
#else
    if (n != 0)
        memcpy(w->buf + w->off, src, n);
#endif
    w->off += n;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_wr_zero(struct pcp_wr *w, size_t n) {
    if (pcp_wr_left(w) < n)
        return PCP_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *pcp_wr_at(buf, off, i) = 0;
#else
    if (n != 0)
        memset(w->buf + w->off, 0, n);
#endif
    w->off += n;
    return PCP_OK;
}

/* Sets the n bytes at at to v, big-endian: fills in a length field that was
 * written as zero. */
PCP_INLINE void pcp_wr_put(struct pcp_wr *w, size_t at, uint32_t v,
                           size_t n) {
    uint8_t *buf = w->buf;
    for (size_t i = 0; i < n; i++)
        *pcp_wr_at(buf, at, i) = (uint8_t)(v >> 8 * (n - 1 - i));
}

/* Zero bytes that pad n bytes to a multiple of align. */
PCP_INLINE size_t pcp_pad_len(size_t n, size_t align) {
    return (align - n % align) % align;
}

#define PCP_CHECK(cond) \
    do { \
        if (!(cond)) \
            return false; \
    } while (0)

#define PCP_TRY(expr) \
    do { \
        pcp_status st_ = (expr); \
        if (st_ != PCP_OK) \
            return st_; \
    } while (0)

/* ---- struct Option ------------------------------------------------------ */

/* Option with offsets into the decoded buffer for views. */
struct pcp_option_core {
    enum pcp_option_code code;
    struct pcp_span data;
};

PCP_INLINE bool pcp_option_read(struct pcp_rd *r,
                                struct pcp_option_core *out) {
    PCP_CHECK(pcp_rd_u8(r, &out->code));
    PCP_CHECK(pcp_rd_skip(r, 1));
    uint16_t data_len;
    PCP_CHECK(pcp_rd_u16(r, &data_len));
    PCP_CHECK(pcp_rd_bytes(r, &out->data, data_len));
    return pcp_rd_skip(r, pcp_pad_len(data_len, 4));
}

PCP_INLINE pcp_status pcp_option_data_begin(struct pcp_wr *w,
                                            const struct pcp_option *in,
                                            struct pcp_mark *mark) {
    PCP_TRY(pcp_wr_u8(w, in->code));
    PCP_TRY(pcp_wr_zero(w, 1));
    mark->length_at = w->off;
    PCP_TRY(pcp_wr_zero(w, 2));
    mark->start = w->off;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_option_data_end(struct pcp_wr *w,
                                          const struct pcp_option *in,
                                          struct pcp_mark *mark) {
    (void)in;
    size_t len = w->off - mark->start;
    if (len > 0xffff)
        return PCP_INVALID;
    pcp_wr_put(w, mark->length_at, (uint32_t)len, 2);
    PCP_TRY(pcp_wr_zero(w, pcp_pad_len(len, 4)));
    return PCP_OK;
}

/* ---- Option[..] --------------------------------------------------------- */

/* Consumes the rest of r. Fails unless it is a whole number of Options. */
PCP_INLINE bool pcp_option_list_read(struct pcp_rd *r, struct pcp_span *out) {
    size_t start = r->off;
    struct pcp_option_core tmp;
    /* Each Option takes at least 4 bytes, which bounds the loop. */
    PCP_REPEAT(pcp_rd_left(r) / 4) {
        if (r->off == r->end)
            break;
        PCP_CHECK(pcp_option_read(r, &tmp));
    }
    out->off = start;
    out->len = r->off - start;
    return r->off == r->end;
}

/* ---- struct Announce ---------------------------------------------------- */

/* Announce with offsets into the decoded buffer for views. */
struct pcp_announce_core {
    struct pcp_span options;
};

PCP_INLINE bool pcp_announce_read(struct pcp_rd *r,
                                  struct pcp_announce_core *out) {
    return pcp_option_list_read(r, &out->options);
}

PCP_INLINE pcp_status pcp_announce_options_begin(struct pcp_wr *w,
                                                 const struct pcp_announce *in,
                                                 struct pcp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_announce_options_end(struct pcp_wr *w,
                                               const struct pcp_announce *in,
                                               struct pcp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return PCP_OK;
}

/* ---- struct Map --------------------------------------------------------- */

/* Map with offsets into the decoded buffer for views. */
struct pcp_map_core {
    uint8_t nonce[12];
    uint8_t protocol;
    uint16_t internal_port;
    uint16_t external_port;
    uint8_t external_ip[16];
    struct pcp_span options;
};

PCP_INLINE bool pcp_map_read(struct pcp_rd *r, struct pcp_map_core *out) {
    PCP_CHECK(pcp_rd_raw(r, out->nonce, 12));
    PCP_CHECK(pcp_rd_u8(r, &out->protocol));
    PCP_CHECK(pcp_rd_skip(r, 3));
    PCP_CHECK(pcp_rd_u16(r, &out->internal_port));
    PCP_CHECK(pcp_rd_u16(r, &out->external_port));
    PCP_CHECK(pcp_rd_raw(r, out->external_ip, 16));
    return pcp_option_list_read(r, &out->options);
}

PCP_INLINE pcp_status pcp_map_options_begin(struct pcp_wr *w,
                                            const struct pcp_map *in,
                                            struct pcp_mark *mark) {
    PCP_TRY(pcp_wr_raw(w, in->nonce, 12));
    PCP_TRY(pcp_wr_u8(w, in->protocol));
    PCP_TRY(pcp_wr_zero(w, 3));
    PCP_TRY(pcp_wr_u16(w, in->internal_port));
    PCP_TRY(pcp_wr_u16(w, in->external_port));
    PCP_TRY(pcp_wr_raw(w, in->external_ip, 16));
    mark->start = w->off;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_map_options_end(struct pcp_wr *w,
                                          const struct pcp_map *in,
                                          struct pcp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return PCP_OK;
}

/* ---- struct Peer -------------------------------------------------------- */

/* Peer with offsets into the decoded buffer for views. */
struct pcp_peer_core {
    uint8_t nonce[12];
    uint8_t protocol;
    uint16_t internal_port;
    uint16_t external_port;
    uint8_t external_ip[16];
    uint16_t remote_port;
    uint8_t remote_ip[16];
    struct pcp_span options;
};

PCP_INLINE bool pcp_peer_read(struct pcp_rd *r, struct pcp_peer_core *out) {
    PCP_CHECK(pcp_rd_raw(r, out->nonce, 12));
    PCP_CHECK(pcp_rd_u8(r, &out->protocol));
    PCP_CHECK(pcp_rd_skip(r, 3));
    PCP_CHECK(pcp_rd_u16(r, &out->internal_port));
    PCP_CHECK(pcp_rd_u16(r, &out->external_port));
    PCP_CHECK(pcp_rd_raw(r, out->external_ip, 16));
    PCP_CHECK(pcp_rd_u16(r, &out->remote_port));
    PCP_CHECK(pcp_rd_skip(r, 2));
    PCP_CHECK(pcp_rd_raw(r, out->remote_ip, 16));
    return pcp_option_list_read(r, &out->options);
}

PCP_INLINE pcp_status pcp_peer_options_begin(struct pcp_wr *w,
                                             const struct pcp_peer *in,
                                             struct pcp_mark *mark) {
    PCP_TRY(pcp_wr_raw(w, in->nonce, 12));
    PCP_TRY(pcp_wr_u8(w, in->protocol));
    PCP_TRY(pcp_wr_zero(w, 3));
    PCP_TRY(pcp_wr_u16(w, in->internal_port));
    PCP_TRY(pcp_wr_u16(w, in->external_port));
    PCP_TRY(pcp_wr_raw(w, in->external_ip, 16));
    PCP_TRY(pcp_wr_u16(w, in->remote_port));
    PCP_TRY(pcp_wr_zero(w, 2));
    PCP_TRY(pcp_wr_raw(w, in->remote_ip, 16));
    mark->start = w->off;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_peer_options_end(struct pcp_wr *w,
                                           const struct pcp_peer *in,
                                           struct pcp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return PCP_OK;
}

/* ---- message Request ---------------------------------------------------- */

/* Request with offsets into the decoded buffer for views. */
struct pcp_request_core {
    uint8_t version;
    enum pcp_opcode opcode;  /* selects body */
    uint32_t lifetime;
    uint8_t client_ip[16];
    union {
        struct pcp_announce_core announce;  /* ANNOUNCE */
        struct pcp_map_core      map;       /* MAP */
        struct pcp_peer_core     peer;      /* PEER */
        struct pcp_span          unknown;   /* any other value */
    } body;
};

PCP_INLINE bool pcp_request_body_read(struct pcp_rd *r,
                                      struct pcp_request_core *out) {
    switch (out->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        return pcp_announce_read(r, &out->body.announce);
    case PCP_OPCODE_MAP:
        return pcp_map_read(r, &out->body.map);
    case PCP_OPCODE_PEER:
        return pcp_peer_read(r, &out->body.peer);
    default:
        return pcp_rd_rest(r, &out->body.unknown);
    }
}

PCP_INLINE bool pcp_request_read(struct pcp_rd *r,
                                 struct pcp_request_core *out) {
    PCP_CHECK(pcp_rd_u8(r, &out->version));
    uint8_t bits1;
    PCP_CHECK(pcp_rd_u8(r, &bits1));
    PCP_CHECK((bits1 >> 7) == 0);
    out->opcode = (enum pcp_opcode)(bits1 & 0x7f);
    PCP_CHECK(pcp_rd_skip(r, 2));
    PCP_CHECK(pcp_rd_u32(r, &out->lifetime));
    PCP_CHECK(pcp_rd_raw(r, out->client_ip, 16));
    return pcp_request_body_read(r, out);
}

/* Decode one Request; views in *out are offsets into buf. */
PCP_INLINE pcp_status pcp_request_core_decode(struct pcp_request_core *out,
                                              const uint8_t *buf, size_t len) {
    if (len > PCP_REQUEST_MAX_SIZE)
        return PCP_INVALID;
#ifdef __bpf__
    if (len > PCP_CAP)
        return PCP_INVALID;
#endif
    struct pcp_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!pcp_request_read(&r, out) || r.off != r.end)
        return PCP_INVALID;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_request_body_begin(struct pcp_wr *w,
                                             const struct pcp_request *in,
                                             struct pcp_mark *mark) {
    PCP_TRY(pcp_wr_u8(w, in->version));
    if (in->opcode > 0x7f)
        return PCP_INVALID;
    PCP_TRY(pcp_wr_u8(w, (uint8_t)(in->opcode)));
    PCP_TRY(pcp_wr_zero(w, 2));
    PCP_TRY(pcp_wr_u32(w, in->lifetime));
    PCP_TRY(pcp_wr_raw(w, in->client_ip, 16));
    mark->start = w->off;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_request_body_end(struct pcp_wr *w,
                                           const struct pcp_request *in,
                                           struct pcp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return PCP_OK;
}

/* ---- message Response --------------------------------------------------- */

/* Response with offsets into the decoded buffer for views. */
struct pcp_response_core {
    uint8_t version;
    enum pcp_opcode opcode;  /* selects body */
    enum pcp_result result;
    uint32_t lifetime;
    uint32_t epoch;
    union {
        struct pcp_announce_core announce;  /* ANNOUNCE */
        struct pcp_map_core      map;       /* MAP */
        struct pcp_peer_core     peer;      /* PEER */
        struct pcp_span          unknown;   /* any other value */
    } body;
};

PCP_INLINE bool pcp_response_body_read(struct pcp_rd *r,
                                       struct pcp_response_core *out) {
    switch (out->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        return pcp_announce_read(r, &out->body.announce);
    case PCP_OPCODE_MAP:
        return pcp_map_read(r, &out->body.map);
    case PCP_OPCODE_PEER:
        return pcp_peer_read(r, &out->body.peer);
    default:
        return pcp_rd_rest(r, &out->body.unknown);
    }
}

PCP_INLINE bool pcp_response_read(struct pcp_rd *r,
                                  struct pcp_response_core *out) {
    PCP_CHECK(pcp_rd_u8(r, &out->version));
    uint8_t bits1;
    PCP_CHECK(pcp_rd_u8(r, &bits1));
    PCP_CHECK((bits1 >> 7) == 1);
    out->opcode = (enum pcp_opcode)(bits1 & 0x7f);
    PCP_CHECK(pcp_rd_skip(r, 1));
    PCP_CHECK(pcp_rd_u8(r, &out->result));
    PCP_CHECK(pcp_rd_u32(r, &out->lifetime));
    PCP_CHECK(pcp_rd_u32(r, &out->epoch));
    PCP_CHECK(pcp_rd_skip(r, 12));
    return pcp_response_body_read(r, out);
}

/* Decode one Response; views in *out are offsets into buf. */
PCP_INLINE pcp_status pcp_response_core_decode(struct pcp_response_core *out,
                                               const uint8_t *buf,
                                               size_t len) {
    if (len > PCP_RESPONSE_MAX_SIZE)
        return PCP_INVALID;
#ifdef __bpf__
    if (len > PCP_CAP)
        return PCP_INVALID;
#endif
    struct pcp_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!pcp_response_read(&r, out) || r.off != r.end)
        return PCP_INVALID;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_response_body_begin(struct pcp_wr *w,
                                              const struct pcp_response *in,
                                              struct pcp_mark *mark) {
    PCP_TRY(pcp_wr_u8(w, in->version));
    if (in->opcode > 0x7f)
        return PCP_INVALID;
    PCP_TRY(pcp_wr_u8(w, (uint8_t)(0x80 | in->opcode)));
    PCP_TRY(pcp_wr_zero(w, 1));
    PCP_TRY(pcp_wr_u8(w, in->result));
    PCP_TRY(pcp_wr_u32(w, in->lifetime));
    PCP_TRY(pcp_wr_u32(w, in->epoch));
    PCP_TRY(pcp_wr_zero(w, 12));
    mark->start = w->off;
    return PCP_OK;
}

PCP_INLINE pcp_status pcp_response_body_end(struct pcp_wr *w,
                                            const struct pcp_response *in,
                                            struct pcp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return PCP_OK;
}

#endif
