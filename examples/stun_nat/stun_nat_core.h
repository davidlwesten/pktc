/* Generated from stun_nat.pkt -- do not edit.
 *
 * The layer under stun_nat_gen.c: decoding, with views as offsets into the
 * buffer rather than pointers, and the write cursor. It is not a stable API
 * and may change in any pktc release. A BPF program can include it directly:
 * built for BPF, every read and write is masked to STUN_CAP, a power of
 * two the program may define first (default 2048). The buffer must hold
 * STUN_CAP bytes, and longer messages are rejected, as are lists of more
 * than STUN_LIST_MAX elements (default 32), which keeps each loop within
 * what the verifier explores.
 */
#ifndef STUN_NAT_CORE_H
#define STUN_NAT_CORE_H

#include "stun_core.h"
#include "stun_nat_gen.h"

static_assert(STUN_SCHEMA_HASH == 0x7abbcaf491895ddc,
              "stun_core.h is not the one stun_nat.pkt was generated against");

/* ---- message ChangeRequest ---------------------------------------------- */

STUN_INLINE bool stun_nat_change_request_read(
    struct stun_rd *r, struct stun_nat_change_request *out) {
    uint32_t bits0;
    STUN_CHECK(stun_rd_u32(r, &bits0));
    out->change_ip = (uint8_t)((bits0 >> 2) & 0x1);
    out->change_port = (uint8_t)((bits0 >> 1) & 0x1);
    return true;
}

/* Decode one ChangeRequest; views in *out are offsets into buf. */
STUN_INLINE stun_status stun_nat_change_request_core_decode(
    struct stun_nat_change_request *out, const uint8_t *buf, size_t len) {
#ifdef __bpf__
    if (len > STUN_CAP)
        return STUN_INVALID;
#endif
    struct stun_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!stun_nat_change_request_read(&r, out) || r.off != r.end)
        return STUN_INVALID;
    return STUN_OK;
}

STUN_INLINE stun_status stun_nat_change_request_write(
    struct stun_wr *w, const struct stun_nat_change_request *in) {
    if (in->change_ip > 0x1)
        return STUN_INVALID;
    if (in->change_port > 0x1)
        return STUN_INVALID;
    STUN_TRY(stun_wr_u32(w, (uint32_t)(((uint32_t)in->change_ip << 2) |
                                       ((uint32_t)in->change_port << 1))));
    return STUN_OK;
}

/* ---- message ResponsePort ----------------------------------------------- */

STUN_INLINE bool stun_nat_response_port_read(
    struct stun_rd *r, struct stun_nat_response_port *out) {
    STUN_CHECK(stun_rd_u16(r, &out->port));
    return stun_rd_skip(r, 2);
}

/* Decode one ResponsePort; views in *out are offsets into buf. */
STUN_INLINE stun_status stun_nat_response_port_core_decode(
    struct stun_nat_response_port *out, const uint8_t *buf, size_t len) {
#ifdef __bpf__
    if (len > STUN_CAP)
        return STUN_INVALID;
#endif
    struct stun_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!stun_nat_response_port_read(&r, out) || r.off != r.end)
        return STUN_INVALID;
    return STUN_OK;
}

STUN_INLINE stun_status stun_nat_response_port_write(
    struct stun_wr *w, const struct stun_nat_response_port *in) {
    STUN_TRY(stun_wr_u16(w, in->port));
    return stun_wr_zero(w, 2);
}

/* ---- message Padding ---------------------------------------------------- */

/* Padding with offsets into the decoded buffer for views. */
struct stun_nat_padding_core {
    struct stun_span bytes;
};

STUN_INLINE bool stun_nat_padding_read(struct stun_rd *r,
                                       struct stun_nat_padding_core *out) {
    return stun_rd_rest(r, &out->bytes);
}

/* Decode one Padding; views in *out are offsets into buf. */
STUN_INLINE stun_status stun_nat_padding_core_decode(
    struct stun_nat_padding_core *out, const uint8_t *buf, size_t len) {
#ifdef __bpf__
    if (len > STUN_CAP)
        return STUN_INVALID;
#endif
    struct stun_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!stun_nat_padding_read(&r, out) || r.off != r.end)
        return STUN_INVALID;
    return STUN_OK;
}

STUN_INLINE stun_status stun_nat_padding_bytes_begin(
    struct stun_wr *w, const struct stun_nat_padding *in,
    struct stun_mark *mark) {
    (void)in;
    mark->start = w->off;
    return STUN_OK;
}

STUN_INLINE stun_status stun_nat_padding_bytes_end(
    struct stun_wr *w, const struct stun_nat_padding *in,
    struct stun_mark *mark) {
    (void)w;
    (void)in;
    (void)mark;
    return STUN_OK;
}

#endif
