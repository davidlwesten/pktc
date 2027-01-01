/* Generated from tftp.pkt -- do not edit.
 *
 * The layer under tftp_gen.c: decoding, with views as offsets into the
 * buffer rather than pointers, and the write cursor. It is not a stable API
 * and may change in any pktc release. A BPF program can include it directly:
 * built for BPF, every read and write is masked to TFTP_CAP, a power of
 * two the program may define first (default 2048). The buffer must hold
 * TFTP_CAP bytes, and longer messages are rejected, as are lists of more
 * than TFTP_LIST_MAX elements (default 32), which keeps each loop within
 * what the verifier explores.
 */
#ifndef TFTP_CORE_H
#define TFTP_CORE_H

#include "tftp_gen.h"

/* Identifies this header, for schemas that extend this one. */
constexpr uint64_t TFTP_SCHEMA_HASH = 0x8ca94121de12cc7b;

#ifdef __bpf__
#ifndef TFTP_CAP
#define TFTP_CAP 2048
#endif
static_assert((TFTP_CAP & (TFTP_CAP - 1)) == 0,
              "TFTP_CAP must be a power of two");
#ifndef TFTP_LIST_MAX
#define TFTP_LIST_MAX 32
#endif
#define TFTP_INLINE static inline __attribute__((always_inline))
#define TFTP_AT(off) ((off) & (TFTP_CAP - 1))
/* Whether *n is nonzero. The empty asm hides *n from the compiler, which
 * could otherwise prove the loop ends on its own and drop the count, leaving
 * the verifier a loop it cannot bound. It is libbpf's barrier_var(). */
TFTP_INLINE bool tftp_more(size_t *n) {
    __asm__ volatile("" : "+r"(*n));
    return *n != 0;
}

#define TFTP_REPEAT(n) \
    for (size_t tftp_n_ = (n) < TFTP_LIST_MAX ? (n) : TFTP_LIST_MAX; \
         tftp_more(&tftp_n_); tftp_n_--)
#else
#include <string.h>

#define TFTP_INLINE static inline
#define TFTP_AT(off) (off)
#define TFTP_REPEAT(n) \
    for (size_t tftp_n_ = (n); tftp_n_ != 0; tftp_n_--)
#endif

/* ---- wire primitives ---------------------------------------------------- */

/* Read cursor over buf[off, end). Every read checks bounds first. */
struct tftp_rd {
    const uint8_t *buf;
    size_t off;
    size_t end;
};

/* Write cursor over buf[off, end). Every write checks bounds first. */
struct tftp_wr {
    uint8_t *buf;
    size_t off;
    size_t end;
};

/* A view decoded from buf, as an offset into it and a length. */
struct tftp_span {
    size_t off;
    size_t len;
};

/* A field being written in place, between its _begin and _end: its contents
 * start at start, and its length, if it has one, goes at length_at. */
struct tftp_mark {
    size_t start;
    size_t length_at;
};

TFTP_INLINE size_t tftp_rd_left(const struct tftp_rd *r) {
    return r->end - r->off;
}

/* The byte i past the cursor; callers check bounds first. */
TFTP_INLINE uint8_t tftp_rd_at(const struct tftp_rd *r, size_t i) {
    return r->buf[TFTP_AT(r->off + i)];
}

TFTP_INLINE bool tftp_rd_u16(struct tftp_rd *r, uint16_t *v) {
    if (tftp_rd_left(r) < 2)
        return false;
    *v = (uint16_t)((uint16_t)tftp_rd_at(r, 0) << 8 | tftp_rd_at(r, 1));
    r->off += 2;
    return true;
}

TFTP_INLINE bool tftp_rd_cstr(struct tftp_rd *r, struct tftp_span *v) {
    for (size_t i = 0; i < tftp_rd_left(r); i++) {
        if (tftp_rd_at(r, i) == 0) {
            v->off = r->off;
            v->len = i;
            r->off += i + 1;
            return true;
        }
    }
    return false;
}

TFTP_INLINE bool tftp_rd_rest(struct tftp_rd *r, struct tftp_span *v) {
    v->off = r->off;
    v->len = tftp_rd_left(r);
    r->off = r->end;
    return true;
}

TFTP_INLINE size_t tftp_wr_left(const struct tftp_wr *w) {
    return w->end - w->off;
}

/* Where the byte i past the cursor goes; callers check bounds first. Writers
 * take the buffer and offset into locals first: a byte store could alias the
 * cursor, which would make the compiler reload it after every byte. */
TFTP_INLINE uint8_t *tftp_wr_at(uint8_t *buf, size_t off, size_t i) {
    return &buf[TFTP_AT(off + i)];
}

TFTP_INLINE tftp_status tftp_wr_u8(struct tftp_wr *w, uint8_t v) {
    if (tftp_wr_left(w) < 1)
        return TFTP_NOSPACE;
    *tftp_wr_at(w->buf, w->off, 0) = v;
    w->off += 1;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_wr_u16(struct tftp_wr *w, uint16_t v) {
    if (tftp_wr_left(w) < 2)
        return TFTP_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *tftp_wr_at(buf, off, 0) = (uint8_t)(v >> 8);
    *tftp_wr_at(buf, off, 1) = (uint8_t)v;
    w->off = off + 2;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_wr_raw(struct tftp_wr *w,
                                  const void *restrict src, size_t n) {
    if (tftp_wr_left(w) < n)
        return TFTP_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *tftp_wr_at(buf, off, i) = ((const uint8_t *)src)[i];
#else
    if (n != 0)
        memcpy(w->buf + w->off, src, n);
#endif
    w->off += n;
    return TFTP_OK;
}

/* Ends a cstr written from start: it must hold no NUL of its own. */
TFTP_INLINE tftp_status tftp_wr_nul(struct tftp_wr *w, size_t start) {
#ifdef __bpf__
    for (size_t i = start; i < w->off; i++)
        if (*tftp_wr_at(w->buf, i, 0) == 0)
            return TFTP_INVALID;
#else
    if (memchr(w->buf + start, 0, w->off - start) != NULL)
        return TFTP_INVALID;
#endif
    return tftp_wr_u8(w, 0);
}

TFTP_INLINE size_t tftp_cstr_size(const struct tftp_cstr *v) {
    return v->len + 1;
}

#define TFTP_CHECK(cond) \
    do { \
        if (!(cond)) \
            return false; \
    } while (0)

#define TFTP_TRY(expr) \
    do { \
        tftp_status st_ = (expr); \
        if (st_ != TFTP_OK) \
            return st_; \
    } while (0)

/* ---- struct Option ------------------------------------------------------ */

/* Option with offsets into the decoded buffer for views. */
struct tftp_option_core {
    struct tftp_span name;
    struct tftp_span value;
};

TFTP_INLINE bool tftp_option_read(struct tftp_rd *r,
                                  struct tftp_option_core *out) {
    TFTP_CHECK(tftp_rd_cstr(r, &out->name));
    return tftp_rd_cstr(r, &out->value);
}

TFTP_INLINE tftp_status tftp_option_name_begin(struct tftp_wr *w,
                                               const struct tftp_option *in,
                                               struct tftp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_option_name_end(struct tftp_wr *w,
                                             const struct tftp_option *in,
                                             struct tftp_mark *mark) {
    (void)in;
    TFTP_TRY(tftp_wr_nul(w, mark->start));
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_option_value_begin(struct tftp_wr *w,
                                                const struct tftp_option *in,
                                                struct tftp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_option_value_end(struct tftp_wr *w,
                                              const struct tftp_option *in,
                                              struct tftp_mark *mark) {
    (void)in;
    TFTP_TRY(tftp_wr_nul(w, mark->start));
    return TFTP_OK;
}

/* ---- Option[..] --------------------------------------------------------- */

/* Consumes the rest of r. Fails unless it is a whole number of Options. */
TFTP_INLINE bool tftp_option_list_read(struct tftp_rd *r,
                                       struct tftp_span *out) {
    size_t start = r->off;
    struct tftp_option_core tmp;
    /* Each Option takes at least 2 bytes, which bounds the loop. */
    TFTP_REPEAT(tftp_rd_left(r) / 2) {
        if (r->off == r->end)
            break;
        TFTP_CHECK(tftp_option_read(r, &tmp));
    }
    out->off = start;
    out->len = r->off - start;
    return r->off == r->end;
}

/* ---- struct Request ----------------------------------------------------- */

/* Request with offsets into the decoded buffer for views. */
struct tftp_request_core {
    struct tftp_span filename;
    struct tftp_span mode;
    struct tftp_span options;
};

TFTP_INLINE bool tftp_request_read(struct tftp_rd *r,
                                   struct tftp_request_core *out) {
    TFTP_CHECK(tftp_rd_cstr(r, &out->filename));
    TFTP_CHECK(tftp_rd_cstr(r, &out->mode));
    return tftp_option_list_read(r, &out->options);
}

TFTP_INLINE tftp_status tftp_request_filename_begin(
    struct tftp_wr *w, const struct tftp_request *in, struct tftp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_request_filename_end(
    struct tftp_wr *w, const struct tftp_request *in, struct tftp_mark *mark) {
    (void)in;
    TFTP_TRY(tftp_wr_nul(w, mark->start));
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_request_mode_begin(struct tftp_wr *w,
                                                const struct tftp_request *in,
                                                struct tftp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_request_mode_end(struct tftp_wr *w,
                                              const struct tftp_request *in,
                                              struct tftp_mark *mark) {
    (void)in;
    TFTP_TRY(tftp_wr_nul(w, mark->start));
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_request_options_begin(
    struct tftp_wr *w, const struct tftp_request *in, struct tftp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_request_options_end(struct tftp_wr *w,
                                                 const struct tftp_request *in,
                                                 struct tftp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return TFTP_OK;
}

/* ---- struct Data -------------------------------------------------------- */

/* Data with offsets into the decoded buffer for views. */
struct tftp_data_core {
    uint16_t block;
    struct tftp_span data;
};

TFTP_INLINE bool tftp_data_read(struct tftp_rd *r,
                                struct tftp_data_core *out) {
    TFTP_CHECK(tftp_rd_u16(r, &out->block));
    return tftp_rd_rest(r, &out->data);
}

TFTP_INLINE tftp_status tftp_data_data_begin(struct tftp_wr *w,
                                             const struct tftp_data *in,
                                             struct tftp_mark *mark) {
    TFTP_TRY(tftp_wr_u16(w, in->block));
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_data_data_end(struct tftp_wr *w,
                                           const struct tftp_data *in,
                                           struct tftp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return TFTP_OK;
}

/* ---- struct Ack --------------------------------------------------------- */

TFTP_INLINE bool tftp_ack_read(struct tftp_rd *r, struct tftp_ack *out) {
    return tftp_rd_u16(r, &out->block);
}

TFTP_INLINE tftp_status tftp_ack_write(struct tftp_wr *w,
                                       const struct tftp_ack *in) {
    return tftp_wr_u16(w, in->block);
}

/* ---- struct Error ------------------------------------------------------- */

/* Error with offsets into the decoded buffer for views. */
struct tftp_error_core {
    uint16_t code;
    struct tftp_span message;
};

TFTP_INLINE bool tftp_error_read(struct tftp_rd *r,
                                 struct tftp_error_core *out) {
    TFTP_CHECK(tftp_rd_u16(r, &out->code));
    return tftp_rd_cstr(r, &out->message);
}

TFTP_INLINE tftp_status tftp_error_message_begin(struct tftp_wr *w,
                                                 const struct tftp_error *in,
                                                 struct tftp_mark *mark) {
    TFTP_TRY(tftp_wr_u16(w, in->code));
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_error_message_end(struct tftp_wr *w,
                                               const struct tftp_error *in,
                                               struct tftp_mark *mark) {
    (void)in;
    TFTP_TRY(tftp_wr_nul(w, mark->start));
    return TFTP_OK;
}

/* ---- struct Oack -------------------------------------------------------- */

/* Oack with offsets into the decoded buffer for views. */
struct tftp_oack_core {
    struct tftp_span options;
};

TFTP_INLINE bool tftp_oack_read(struct tftp_rd *r,
                                struct tftp_oack_core *out) {
    return tftp_option_list_read(r, &out->options);
}

TFTP_INLINE tftp_status tftp_oack_options_begin(struct tftp_wr *w,
                                                const struct tftp_oack *in,
                                                struct tftp_mark *mark) {
    (void)in;
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_oack_options_end(struct tftp_wr *w,
                                              const struct tftp_oack *in,
                                              struct tftp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return TFTP_OK;
}

/* ---- message Packet ----------------------------------------------------- */

/* Packet with offsets into the decoded buffer for views. */
struct tftp_packet_core {
    enum tftp_opcode opcode;  /* selects body */
    union {
        struct tftp_request_core request;  /* RRQ, WRQ */
        struct tftp_data_core    data;     /* DATA */
        struct tftp_ack          ack;      /* ACK */
        struct tftp_error_core   error;    /* ERROR */
        struct tftp_oack_core    oack;     /* OACK */
    } body;
};

TFTP_INLINE bool tftp_packet_body_read(struct tftp_rd *r,
                                       struct tftp_packet_core *out) {
    switch (out->opcode) {
    case TFTP_OPCODE_RRQ:
    case TFTP_OPCODE_WRQ:
        return tftp_request_read(r, &out->body.request);
    case TFTP_OPCODE_DATA:
        return tftp_data_read(r, &out->body.data);
    case TFTP_OPCODE_ACK:
        return tftp_ack_read(r, &out->body.ack);
    case TFTP_OPCODE_ERROR:
        return tftp_error_read(r, &out->body.error);
    case TFTP_OPCODE_OACK:
        return tftp_oack_read(r, &out->body.oack);
    default:
        return false; /* unknown tag */
    }
}

TFTP_INLINE bool tftp_packet_read(struct tftp_rd *r,
                                  struct tftp_packet_core *out) {
    TFTP_CHECK(tftp_rd_u16(r, &out->opcode));
    return tftp_packet_body_read(r, out);
}

/* Decode one Packet; views in *out are offsets into buf. */
TFTP_INLINE tftp_status tftp_packet_core_decode(struct tftp_packet_core *out,
                                                const uint8_t *buf,
                                                size_t len) {
#ifdef __bpf__
    if (len > TFTP_CAP)
        return TFTP_INVALID;
#endif
    struct tftp_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!tftp_packet_read(&r, out) || r.off != r.end)
        return TFTP_INVALID;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_packet_body_begin(struct tftp_wr *w,
                                               const struct tftp_packet *in,
                                               struct tftp_mark *mark) {
    TFTP_TRY(tftp_wr_u16(w, in->opcode));
    mark->start = w->off;
    return TFTP_OK;
}

TFTP_INLINE tftp_status tftp_packet_body_end(struct tftp_wr *w,
                                             const struct tftp_packet *in,
                                             struct tftp_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return TFTP_OK;
}

#endif
