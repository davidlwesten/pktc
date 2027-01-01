/* Generated from ntp.pkt -- do not edit. */
#include "ntp_core.h"

#include <string.h>

/* ---- wire primitives ---------------------------------------------------- */

/* Write cursor over [p, end). */
struct ntp_wr {
    uint8_t *p;
    uint8_t *end;
};

/* base + off, without adding to a null base. */
static const uint8_t *ntp_ptr(const uint8_t *base, size_t off) {
    return off != 0 ? base + off : base;
}

static size_t ntp_wr_left(const struct ntp_wr *w) {
    return (size_t)(w->end - w->p);
}

static ntp_status ntp_wr_u8(struct ntp_wr *w, uint8_t v) {
    if (ntp_wr_left(w) < 1)
        return NTP_NOSPACE;
    w->p[0] = v;
    w->p += 1;
    return NTP_OK;
}

static ntp_status ntp_wr_u16(struct ntp_wr *w, uint16_t v) {
    if (ntp_wr_left(w) < 2)
        return NTP_NOSPACE;
    w->p[0] = (uint8_t)(v >> 8);
    w->p[1] = (uint8_t)v;
    w->p += 2;
    return NTP_OK;
}

static ntp_status ntp_wr_u32(struct ntp_wr *w, uint32_t v) {
    if (ntp_wr_left(w) < 4)
        return NTP_NOSPACE;
    w->p[0] = (uint8_t)(v >> 24);
    w->p[1] = (uint8_t)(v >> 16);
    w->p[2] = (uint8_t)(v >> 8);
    w->p[3] = (uint8_t)v;
    w->p += 4;
    return NTP_OK;
}

static ntp_status ntp_wr_raw(struct ntp_wr *w, const void *src, size_t n) {
    if (ntp_wr_left(w) < n)
        return NTP_NOSPACE;
    if (n != 0)
        memcpy(w->p, src, n);
    w->p += n;
    return NTP_OK;
}

static ntp_status ntp_wr_zero(struct ntp_wr *w, size_t n) {
    if (ntp_wr_left(w) < n)
        return NTP_NOSPACE;
    if (n != 0)
        memset(w->p, 0, n);
    w->p += n;
    return NTP_OK;
}

#define NTP_TRY(expr) \
    do { \
        ntp_status st_ = (expr); \
        if (st_ != NTP_OK) \
            return st_; \
    } while (0)

/* ---- struct Short ------------------------------------------------------- */

static ntp_status ntp_short_write(struct ntp_wr *w,
                                  const struct ntp_short *in) {
    NTP_TRY(ntp_wr_u16(w, in->seconds));
    return ntp_wr_u16(w, in->fraction);
}

static size_t ntp_short_size(const struct ntp_short *in) {
    (void)in;
    return 4;
}

/* ---- struct Timestamp --------------------------------------------------- */

static ntp_status ntp_timestamp_write(struct ntp_wr *w,
                                      const struct ntp_timestamp *in) {
    NTP_TRY(ntp_wr_u32(w, in->seconds));
    return ntp_wr_u32(w, in->fraction);
}

static size_t ntp_timestamp_size(const struct ntp_timestamp *in) {
    (void)in;
    return 8;
}

/* ---- struct Time -------------------------------------------------------- */

static void ntp_time_view(const uint8_t *base, const struct ntp_time_core *in,
                          struct ntp_time *out) {
    out->stratum = in->stratum;
    out->poll = in->poll;
    out->precision = in->precision;
    out->root_delay = in->root_delay;
    out->root_dispersion = in->root_dispersion;
    for (size_t i = 0; i < 4; i++)
        out->reference_id[i] = in->reference_id[i];
    out->reference = in->reference;
    out->origin = in->origin;
    out->receive = in->receive;
    out->transmit = in->transmit;
    out->extensions.ptr = ntp_ptr(base, in->extensions.off);
    out->extensions.len = in->extensions.len;
}

static ntp_status ntp_time_write(struct ntp_wr *w, const struct ntp_time *in) {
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
    return ntp_wr_raw(w, in->extensions.ptr, in->extensions.len);
}

static size_t ntp_time_size(const struct ntp_time *in) {
    return 7
         + ntp_short_size(&in->root_delay)
         + ntp_short_size(&in->root_dispersion)
         + ntp_timestamp_size(&in->reference)
         + ntp_timestamp_size(&in->origin)
         + ntp_timestamp_size(&in->receive)
         + ntp_timestamp_size(&in->transmit)
         + in->extensions.len;
}

/* ---- struct Control ----------------------------------------------------- */

static void ntp_control_view(const uint8_t *base,
                             const struct ntp_control_core *in,
                             struct ntp_control *out) {
    out->response = in->response;
    out->error = in->error;
    out->more = in->more;
    out->opcode = in->opcode;
    out->sequence = in->sequence;
    out->status = in->status;
    out->association_id = in->association_id;
    out->offset = in->offset;
    out->data.ptr = ntp_ptr(base, in->data.off);
    out->data.len = in->data.len;
    out->authenticator.ptr = ntp_ptr(base, in->authenticator.off);
    out->authenticator.len = in->authenticator.len;
}

static ntp_status ntp_control_write(struct ntp_wr *w,
                                    const struct ntp_control *in) {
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
    if (in->data.len > 0xffff)
        return NTP_INVALID;
    NTP_TRY(ntp_wr_u16(w, (uint16_t)(in->data.len)));
    NTP_TRY(ntp_wr_raw(w, in->data.ptr, in->data.len));
    NTP_TRY(ntp_wr_zero(w, ntp_pad_len(in->data.len, 4)));
    return ntp_wr_raw(w, in->authenticator.ptr, in->authenticator.len);
}

static size_t ntp_control_size(const struct ntp_control *in) {
    return 11
         + in->data.len
         + ntp_pad_len(in->data.len, 4)
         + in->authenticator.len;
}

/* ---- message Packet ----------------------------------------------------- */

static void ntp_packet_view(const uint8_t *base,
                            const struct ntp_packet_core *in,
                            struct ntp_packet *out) {
    out->leap = in->leap;
    out->version = in->version;
    out->mode = in->mode;
    switch (in->mode) {
    case NTP_MODE_SYMMETRIC_ACTIVE:
    case NTP_MODE_SYMMETRIC_PASSIVE:
    case NTP_MODE_CLIENT:
    case NTP_MODE_SERVER:
    case NTP_MODE_BROADCAST:
        ntp_time_view(base, &in->body.time, &out->body.time);
        break;
    case NTP_MODE_CONTROL:
        ntp_control_view(base, &in->body.control, &out->body.control);
        break;
    default:
        out->body.unknown.ptr = ntp_ptr(base, in->body.unknown.off);
        out->body.unknown.len = in->body.unknown.len;
        break;
    }
}

static ntp_status ntp_packet_body_write(struct ntp_wr *w,
                                        const struct ntp_packet *in) {
    switch (in->mode) {
    case NTP_MODE_SYMMETRIC_ACTIVE:
    case NTP_MODE_SYMMETRIC_PASSIVE:
    case NTP_MODE_CLIENT:
    case NTP_MODE_SERVER:
    case NTP_MODE_BROADCAST:
        return ntp_time_write(w, &in->body.time);
    case NTP_MODE_CONTROL:
        return ntp_control_write(w, &in->body.control);
    default:
        return ntp_wr_raw(w, in->body.unknown.ptr, in->body.unknown.len);
    }
}

static size_t ntp_packet_body_size(const struct ntp_packet *in) {
    switch (in->mode) {
    case NTP_MODE_SYMMETRIC_ACTIVE:
    case NTP_MODE_SYMMETRIC_PASSIVE:
    case NTP_MODE_CLIENT:
    case NTP_MODE_SERVER:
    case NTP_MODE_BROADCAST:
        return ntp_time_size(&in->body.time);
    case NTP_MODE_CONTROL:
        return ntp_control_size(&in->body.control);
    default:
        return in->body.unknown.len;
    }
}

static ntp_status ntp_packet_write(struct ntp_wr *w,
                                   const struct ntp_packet *in) {
    if (in->leap > 0x3)
        return NTP_INVALID;
    if (in->version > 0x7)
        return NTP_INVALID;
    if (in->mode > 0x7)
        return NTP_INVALID;
    NTP_TRY(ntp_wr_u8(w, (uint8_t)(((uint8_t)in->leap << 6) |
                                   ((uint8_t)in->version << 3) | in->mode)));
    return ntp_packet_body_write(w, in);
}

static size_t ntp_packet_size(const struct ntp_packet *in) {
    return 1 + ntp_packet_body_size(in);
}

ntp_status ntp_packet_decode(struct ntp_packet *out, const uint8_t *buf,
                             size_t len) {
    struct ntp_packet_core core;
    ntp_status st = ntp_packet_core_decode(&core, buf, len);
    if (st == NTP_OK)
        ntp_packet_view(buf, &core, out);
    return st;
}

ntp_status ntp_packet_encode(const struct ntp_packet *in, uint8_t *buf,
                             size_t cap, size_t *written) {
    struct ntp_wr w = { buf, cap != 0 ? buf + cap : buf };
    NTP_TRY(ntp_packet_write(&w, in));
    *written = (size_t)(w.p - buf);
    return NTP_OK;
}

size_t ntp_packet_encoded_size(const struct ntp_packet *in) {
    return ntp_packet_size(in);
}
