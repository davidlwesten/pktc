/* Generated from tftp.pkt -- do not edit. */
#include "tftp_gen.h"

#include <string.h>

/* ---- wire primitives ---------------------------------------------------- */

/* Read cursor over buf[off, end). Every read checks bounds first. */
struct tftp_rd {
    const uint8_t *buf;
    size_t off;
    size_t end;
};

/* Write cursor over [p, end). */
struct tftp_wr {
    uint8_t *p;
    uint8_t *end;
};

/* A view decoded from buf, as an offset into it and a length. */
struct tftp_span {
    size_t off;
    size_t len;
};

static size_t tftp_rd_left(const struct tftp_rd *r) {
    return r->end - r->off;
}

static bool tftp_rd_u16(struct tftp_rd *r, uint16_t *v) {
    if (tftp_rd_left(r) < 2)
        return false;
    *v = (uint16_t)((uint16_t)r->buf[r->off] << 8 | r->buf[r->off + 1]);
    r->off += 2;
    return true;
}

static bool tftp_rd_cstr(struct tftp_rd *r, struct tftp_span *v) {
    for (size_t i = r->off; i < r->end; i++) {
        if (r->buf[i] == 0) {
            v->off = r->off;
            v->len = i - r->off;
            r->off = i + 1;
            return true;
        }
    }
    return false;
}

static bool tftp_rd_rest(struct tftp_rd *r, struct tftp_span *v) {
    v->off = r->off;
    v->len = tftp_rd_left(r);
    r->off = r->end;
    return true;
}

/* base + off, without adding to a null base. */
static const uint8_t *tftp_ptr(const uint8_t *base, size_t off) {
    return off != 0 ? base + off : base;
}

static size_t tftp_wr_left(const struct tftp_wr *w) {
    return (size_t)(w->end - w->p);
}

static tftp_status tftp_wr_u16(struct tftp_wr *w, uint16_t v) {
    if (tftp_wr_left(w) < 2)
        return TFTP_NOSPACE;
    w->p[0] = (uint8_t)(v >> 8);
    w->p[1] = (uint8_t)v;
    w->p += 2;
    return TFTP_OK;
}

static tftp_status tftp_wr_raw(struct tftp_wr *w, const void *src, size_t n) {
    if (tftp_wr_left(w) < n)
        return TFTP_NOSPACE;
    if (n != 0)
        memcpy(w->p, src, n);
    w->p += n;
    return TFTP_OK;
}

static tftp_status tftp_wr_cstr(struct tftp_wr *w, const struct tftp_cstr *v) {
    if (v->len != 0 && memchr(v->ptr, 0, v->len) != NULL)
        return TFTP_INVALID;
    if (tftp_wr_left(w) < v->len + 1)
        return TFTP_NOSPACE;
    tftp_wr_raw(w, v->ptr, v->len);
    w->p[0] = 0;
    w->p += 1;
    return TFTP_OK;
}

static size_t tftp_cstr_size(const struct tftp_cstr *v) {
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

static bool tftp_option_read(struct tftp_rd *r, struct tftp_option_core *out) {
    TFTP_CHECK(tftp_rd_cstr(r, &out->name));
    return tftp_rd_cstr(r, &out->value);
}

static void tftp_option_view(const uint8_t *base,
                             const struct tftp_option_core *in,
                             struct tftp_option *out) {
    out->name.ptr = (const char *)tftp_ptr(base, in->name.off);
    out->name.len = in->name.len;
    out->value.ptr = (const char *)tftp_ptr(base, in->value.off);
    out->value.len = in->value.len;
}

static tftp_status tftp_option_write(struct tftp_wr *w,
                                     const struct tftp_option *in) {
    TFTP_TRY(tftp_wr_cstr(w, &in->name));
    return tftp_wr_cstr(w, &in->value);
}

static size_t tftp_option_size(const struct tftp_option *in) {
    return tftp_cstr_size(&in->name) + tftp_cstr_size(&in->value);
}

/* ---- Option[..] --------------------------------------------------------- */

/* Consumes the rest of r. Fails unless it is a whole number of Options. */
static bool tftp_option_list_read(struct tftp_rd *r, struct tftp_span *out) {
    size_t start = r->off;
    struct tftp_option_core tmp;
    /* Each Option takes at least 2 bytes, which bounds the loop. */
    for (size_t n = tftp_rd_left(r) / 2; n != 0 && r->off != r->end; n--)
        TFTP_CHECK(tftp_option_read(r, &tmp));
    out->off = start;
    out->len = r->off - start;
    return r->off == r->end;
}

static tftp_status tftp_option_list_write(struct tftp_wr *w,
                                          const struct tftp_option_list *in) {
    if (in->items != NULL) {
        for (size_t i = 0; i < in->count; i++)
            TFTP_TRY(tftp_option_write(w, &in->items[i]));
        return TFTP_OK;
    }
    if (in->raw_len == 0)
        return TFTP_OK;
    /* raw may have been filled in by hand: encode never emits bytes that
     * decode would reject. */
    struct tftp_rd r = { in->raw, 0, in->raw_len };
    struct tftp_span check;
    if (!tftp_option_list_read(&r, &check))
        return TFTP_INVALID;
    return tftp_wr_raw(w, in->raw, in->raw_len);
}

static size_t tftp_option_list_size(const struct tftp_option_list *in) {
    if (in->items == NULL)
        return in->raw_len;
    size_t n = 0;
    for (size_t i = 0; i < in->count; i++)
        n += tftp_option_size(&in->items[i]);
    return n;
}

void tftp_option_iter_init(struct tftp_option_iter *it,
                           const struct tftp_option_list *list) {
    it->pos = list->raw;
    it->end = list->raw_len != 0 ? list->raw + list->raw_len : list->raw;
}

bool tftp_option_iter_next(struct tftp_option_iter *it,
                           struct tftp_option *out) {
    if (it->pos == it->end)
        return false;
    struct tftp_rd r = { it->pos, 0, (size_t)(it->end - it->pos) };
    struct tftp_option_core core;
    if (!tftp_option_read(&r, &core))
        return false;
    tftp_option_view(it->pos, &core, out);
    it->pos += r.off;
    return true;
}

/* ---- struct Request ----------------------------------------------------- */

/* Request with offsets into the decoded buffer for views. */
struct tftp_request_core {
    struct tftp_span filename;
    struct tftp_span mode;
    struct tftp_span options;
};

static bool tftp_request_read(struct tftp_rd *r,
                              struct tftp_request_core *out) {
    TFTP_CHECK(tftp_rd_cstr(r, &out->filename));
    TFTP_CHECK(tftp_rd_cstr(r, &out->mode));
    return tftp_option_list_read(r, &out->options);
}

static void tftp_request_view(const uint8_t *base,
                              const struct tftp_request_core *in,
                              struct tftp_request *out) {
    out->filename.ptr = (const char *)tftp_ptr(base, in->filename.off);
    out->filename.len = in->filename.len;
    out->mode.ptr = (const char *)tftp_ptr(base, in->mode.off);
    out->mode.len = in->mode.len;
    out->options.raw = tftp_ptr(base, in->options.off);
    out->options.raw_len = in->options.len;
    out->options.items = NULL;
    out->options.count = 0;
}

static tftp_status tftp_request_write(struct tftp_wr *w,
                                      const struct tftp_request *in) {
    TFTP_TRY(tftp_wr_cstr(w, &in->filename));
    TFTP_TRY(tftp_wr_cstr(w, &in->mode));
    return tftp_option_list_write(w, &in->options);
}

static size_t tftp_request_size(const struct tftp_request *in) {
    return tftp_cstr_size(&in->filename)
         + tftp_cstr_size(&in->mode)
         + tftp_option_list_size(&in->options);
}

/* ---- struct Data -------------------------------------------------------- */

/* Data with offsets into the decoded buffer for views. */
struct tftp_data_core {
    uint16_t block;
    struct tftp_span data;
};

static bool tftp_data_read(struct tftp_rd *r, struct tftp_data_core *out) {
    TFTP_CHECK(tftp_rd_u16(r, &out->block));
    return tftp_rd_rest(r, &out->data);
}

static void tftp_data_view(const uint8_t *base,
                           const struct tftp_data_core *in,
                           struct tftp_data *out) {
    out->block = in->block;
    out->data.ptr = tftp_ptr(base, in->data.off);
    out->data.len = in->data.len;
}

static tftp_status tftp_data_write(struct tftp_wr *w,
                                   const struct tftp_data *in) {
    TFTP_TRY(tftp_wr_u16(w, in->block));
    return tftp_wr_raw(w, in->data.ptr, in->data.len);
}

static size_t tftp_data_size(const struct tftp_data *in) {
    return 2 + in->data.len;
}

/* ---- struct Ack --------------------------------------------------------- */

static bool tftp_ack_read(struct tftp_rd *r, struct tftp_ack *out) {
    return tftp_rd_u16(r, &out->block);
}

static tftp_status tftp_ack_write(struct tftp_wr *w,
                                  const struct tftp_ack *in) {
    return tftp_wr_u16(w, in->block);
}

static size_t tftp_ack_size(const struct tftp_ack *in) {
    (void)in;
    return 2;
}

/* ---- struct Error ------------------------------------------------------- */

/* Error with offsets into the decoded buffer for views. */
struct tftp_error_core {
    uint16_t code;
    struct tftp_span message;
};

static bool tftp_error_read(struct tftp_rd *r, struct tftp_error_core *out) {
    TFTP_CHECK(tftp_rd_u16(r, &out->code));
    return tftp_rd_cstr(r, &out->message);
}

static void tftp_error_view(const uint8_t *base,
                            const struct tftp_error_core *in,
                            struct tftp_error *out) {
    out->code = in->code;
    out->message.ptr = (const char *)tftp_ptr(base, in->message.off);
    out->message.len = in->message.len;
}

static tftp_status tftp_error_write(struct tftp_wr *w,
                                    const struct tftp_error *in) {
    TFTP_TRY(tftp_wr_u16(w, in->code));
    return tftp_wr_cstr(w, &in->message);
}

static size_t tftp_error_size(const struct tftp_error *in) {
    return 2 + tftp_cstr_size(&in->message);
}

/* ---- struct Oack -------------------------------------------------------- */

/* Oack with offsets into the decoded buffer for views. */
struct tftp_oack_core {
    struct tftp_span options;
};

static bool tftp_oack_read(struct tftp_rd *r, struct tftp_oack_core *out) {
    return tftp_option_list_read(r, &out->options);
}

static void tftp_oack_view(const uint8_t *base,
                           const struct tftp_oack_core *in,
                           struct tftp_oack *out) {
    out->options.raw = tftp_ptr(base, in->options.off);
    out->options.raw_len = in->options.len;
    out->options.items = NULL;
    out->options.count = 0;
}

static tftp_status tftp_oack_write(struct tftp_wr *w,
                                   const struct tftp_oack *in) {
    return tftp_option_list_write(w, &in->options);
}

static size_t tftp_oack_size(const struct tftp_oack *in) {
    return tftp_option_list_size(&in->options);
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

static bool tftp_packet_body_read(struct tftp_rd *r,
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

static tftp_status tftp_packet_body_write(struct tftp_wr *w,
                                          const struct tftp_packet *in) {
    switch (in->opcode) {
    case TFTP_OPCODE_RRQ:
    case TFTP_OPCODE_WRQ:
        return tftp_request_write(w, &in->body.request);
    case TFTP_OPCODE_DATA:
        return tftp_data_write(w, &in->body.data);
    case TFTP_OPCODE_ACK:
        return tftp_ack_write(w, &in->body.ack);
    case TFTP_OPCODE_ERROR:
        return tftp_error_write(w, &in->body.error);
    case TFTP_OPCODE_OACK:
        return tftp_oack_write(w, &in->body.oack);
    default:
        return TFTP_INVALID; /* unknown tag */
    }
}

static size_t tftp_packet_body_size(const struct tftp_packet *in) {
    switch (in->opcode) {
    case TFTP_OPCODE_RRQ:
    case TFTP_OPCODE_WRQ:
        return tftp_request_size(&in->body.request);
    case TFTP_OPCODE_DATA:
        return tftp_data_size(&in->body.data);
    case TFTP_OPCODE_ACK:
        return tftp_ack_size(&in->body.ack);
    case TFTP_OPCODE_ERROR:
        return tftp_error_size(&in->body.error);
    case TFTP_OPCODE_OACK:
        return tftp_oack_size(&in->body.oack);
    default:
        return 0; /* unknown tag: encode fails */
    }
}

static bool tftp_packet_read(struct tftp_rd *r, struct tftp_packet_core *out) {
    TFTP_CHECK(tftp_rd_u16(r, &out->opcode));
    return tftp_packet_body_read(r, out);
}

static void tftp_packet_view(const uint8_t *base,
                             const struct tftp_packet_core *in,
                             struct tftp_packet *out) {
    out->opcode = in->opcode;
    switch (in->opcode) {
    case TFTP_OPCODE_RRQ:
    case TFTP_OPCODE_WRQ:
        tftp_request_view(base, &in->body.request, &out->body.request);
        break;
    case TFTP_OPCODE_DATA:
        tftp_data_view(base, &in->body.data, &out->body.data);
        break;
    case TFTP_OPCODE_ACK:
        out->body.ack = in->body.ack;
        break;
    case TFTP_OPCODE_ERROR:
        tftp_error_view(base, &in->body.error, &out->body.error);
        break;
    case TFTP_OPCODE_OACK:
        tftp_oack_view(base, &in->body.oack, &out->body.oack);
        break;
    default:
        break;
    }
}

static tftp_status tftp_packet_write(struct tftp_wr *w,
                                     const struct tftp_packet *in) {
    TFTP_TRY(tftp_wr_u16(w, in->opcode));
    return tftp_packet_body_write(w, in);
}

static size_t tftp_packet_size(const struct tftp_packet *in) {
    return 2 + tftp_packet_body_size(in);
}

tftp_status tftp_packet_decode(struct tftp_packet *out, const uint8_t *buf,
                               size_t len) {
    struct tftp_rd r = { buf, 0, len };
    struct tftp_packet_core core;
    /* The message must account for every byte of the input. */
    if (!tftp_packet_read(&r, &core) || r.off != r.end)
        return TFTP_INVALID;
    tftp_packet_view(buf, &core, out);
    return TFTP_OK;
}

tftp_status tftp_packet_encode(const struct tftp_packet *in, uint8_t *buf,
                               size_t cap, size_t *written) {
    struct tftp_wr w = { buf, cap != 0 ? buf + cap : buf };
    TFTP_TRY(tftp_packet_write(&w, in));
    *written = (size_t)(w.p - buf);
    return TFTP_OK;
}

size_t tftp_packet_encoded_size(const struct tftp_packet *in) {
    return tftp_packet_size(in);
}
