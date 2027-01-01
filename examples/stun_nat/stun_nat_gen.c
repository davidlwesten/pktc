/* Generated from stun_nat.pkt -- do not edit. */
#include "stun_nat_core.h"

/* ---- wire primitives ---------------------------------------------------- */

/* base + off, without adding to a null base. */
static const uint8_t *stun_nat_ptr(const uint8_t *base, size_t off) {
    return off != 0 ? base + off : base;
}

/* ---- message ChangeRequest ---------------------------------------------- */

static size_t stun_nat_change_request_size(
    const struct stun_nat_change_request *in) {
    (void)in;
    return 4;
}

stun_status stun_nat_change_request_decode(struct stun_nat_change_request *out,
                                           const uint8_t *buf, size_t len) {
    return stun_nat_change_request_core_decode(out, buf, len);
}

stun_status stun_nat_change_request_encode(
    const struct stun_nat_change_request *in, uint8_t *buf, size_t cap,
    size_t *written) {
    struct stun_wr w = { buf, 0, cap };
    STUN_TRY(stun_nat_change_request_write(&w, in));
    *written = w.off;
    return STUN_OK;
}

size_t stun_nat_change_request_encoded_size(
    const struct stun_nat_change_request *in) {
    return stun_nat_change_request_size(in);
}

/* ---- message ResponsePort ----------------------------------------------- */

static size_t stun_nat_response_port_size(
    const struct stun_nat_response_port *in) {
    (void)in;
    return 4;
}

stun_status stun_nat_response_port_decode(struct stun_nat_response_port *out,
                                          const uint8_t *buf, size_t len) {
    return stun_nat_response_port_core_decode(out, buf, len);
}

stun_status stun_nat_response_port_encode(
    const struct stun_nat_response_port *in, uint8_t *buf, size_t cap,
    size_t *written) {
    struct stun_wr w = { buf, 0, cap };
    STUN_TRY(stun_nat_response_port_write(&w, in));
    *written = w.off;
    return STUN_OK;
}

size_t stun_nat_response_port_encoded_size(
    const struct stun_nat_response_port *in) {
    return stun_nat_response_port_size(in);
}

/* ---- message Padding ---------------------------------------------------- */

static void stun_nat_padding_view(const uint8_t *base,
                                  const struct stun_nat_padding_core *in,
                                  struct stun_nat_padding *out) {
    out->bytes.ptr = stun_nat_ptr(base, in->bytes.off);
    out->bytes.len = in->bytes.len;
}

static stun_status stun_nat_padding_write(struct stun_wr *w,
                                          const struct stun_nat_padding *in) {
    struct stun_mark mark;
    STUN_TRY(stun_nat_padding_bytes_begin(w, in, &mark));
    STUN_TRY(stun_wr_raw(w, in->bytes.ptr, in->bytes.len));
    STUN_TRY(stun_nat_padding_bytes_end(w, in, &mark));
    return STUN_OK;
}

static size_t stun_nat_padding_size(const struct stun_nat_padding *in) {
    return in->bytes.len;
}

stun_status stun_nat_padding_decode(struct stun_nat_padding *out,
                                    const uint8_t *buf, size_t len) {
    struct stun_nat_padding_core core;
    stun_status st = stun_nat_padding_core_decode(&core, buf, len);
    if (st == STUN_OK)
        stun_nat_padding_view(buf, &core, out);
    return st;
}

stun_status stun_nat_padding_encode(const struct stun_nat_padding *in,
                                    uint8_t *buf, size_t cap,
                                    size_t *written) {
    struct stun_wr w = { buf, 0, cap };
    STUN_TRY(stun_nat_padding_write(&w, in));
    *written = w.off;
    return STUN_OK;
}

size_t stun_nat_padding_encoded_size(const struct stun_nat_padding *in) {
    return stun_nat_padding_size(in);
}
