/* Generated from pcp.pkt -- do not edit. */
#include "pcp_core.h"

#include <string.h>

/* ---- wire primitives ---------------------------------------------------- */

/* Write cursor over [p, end). */
struct pcp_wr {
    uint8_t *p;
    uint8_t *end;
};

/* base + off, without adding to a null base. */
static const uint8_t *pcp_ptr(const uint8_t *base, size_t off) {
    return off != 0 ? base + off : base;
}

static size_t pcp_wr_left(const struct pcp_wr *w) {
    return (size_t)(w->end - w->p);
}

static pcp_status pcp_wr_u8(struct pcp_wr *w, uint8_t v) {
    if (pcp_wr_left(w) < 1)
        return PCP_NOSPACE;
    w->p[0] = v;
    w->p += 1;
    return PCP_OK;
}

static pcp_status pcp_wr_u16(struct pcp_wr *w, uint16_t v) {
    if (pcp_wr_left(w) < 2)
        return PCP_NOSPACE;
    w->p[0] = (uint8_t)(v >> 8);
    w->p[1] = (uint8_t)v;
    w->p += 2;
    return PCP_OK;
}

static pcp_status pcp_wr_u32(struct pcp_wr *w, uint32_t v) {
    if (pcp_wr_left(w) < 4)
        return PCP_NOSPACE;
    w->p[0] = (uint8_t)(v >> 24);
    w->p[1] = (uint8_t)(v >> 16);
    w->p[2] = (uint8_t)(v >> 8);
    w->p[3] = (uint8_t)v;
    w->p += 4;
    return PCP_OK;
}

static pcp_status pcp_wr_raw(struct pcp_wr *w, const void *src, size_t n) {
    if (pcp_wr_left(w) < n)
        return PCP_NOSPACE;
    if (n != 0)
        memcpy(w->p, src, n);
    w->p += n;
    return PCP_OK;
}

static pcp_status pcp_wr_zero(struct pcp_wr *w, size_t n) {
    if (pcp_wr_left(w) < n)
        return PCP_NOSPACE;
    if (n != 0)
        memset(w->p, 0, n);
    w->p += n;
    return PCP_OK;
}

#define PCP_TRY(expr) \
    do { \
        pcp_status st_ = (expr); \
        if (st_ != PCP_OK) \
            return st_; \
    } while (0)

/* ---- struct Option ------------------------------------------------------ */

static void pcp_option_view(const uint8_t *base,
                            const struct pcp_option_core *in,
                            struct pcp_option *out) {
    out->code = in->code;
    out->data.ptr = pcp_ptr(base, in->data.off);
    out->data.len = in->data.len;
}

static pcp_status pcp_option_write(struct pcp_wr *w,
                                   const struct pcp_option *in) {
    PCP_TRY(pcp_wr_u8(w, in->code));
    PCP_TRY(pcp_wr_zero(w, 1));
    if (in->data.len > 0xffff)
        return PCP_INVALID;
    PCP_TRY(pcp_wr_u16(w, (uint16_t)(in->data.len)));
    PCP_TRY(pcp_wr_raw(w, in->data.ptr, in->data.len));
    return pcp_wr_zero(w, pcp_pad_len(in->data.len, 4));
}

static size_t pcp_option_size(const struct pcp_option *in) {
    return 4 + in->data.len + pcp_pad_len(in->data.len, 4);
}

/* ---- Option[..] --------------------------------------------------------- */

static pcp_status pcp_option_list_write(struct pcp_wr *w,
                                        const struct pcp_option_list *in) {
    if (in->items != NULL) {
        for (size_t i = 0; i < in->count; i++)
            PCP_TRY(pcp_option_write(w, &in->items[i]));
        return PCP_OK;
    }
    if (in->raw_len == 0)
        return PCP_OK;
    /* raw may have been filled in by hand: encode never emits bytes that
     * decode would reject. */
    struct pcp_rd r = { in->raw, 0, in->raw_len };
    struct pcp_span check;
    if (!pcp_option_list_read(&r, &check))
        return PCP_INVALID;
    return pcp_wr_raw(w, in->raw, in->raw_len);
}

static size_t pcp_option_list_size(const struct pcp_option_list *in) {
    if (in->items == NULL)
        return in->raw_len;
    size_t n = 0;
    for (size_t i = 0; i < in->count; i++)
        n += pcp_option_size(&in->items[i]);
    return n;
}

void pcp_option_iter_init(struct pcp_option_iter *it,
                          const struct pcp_option_list *list) {
    it->pos = list->raw;
    it->end = list->raw_len != 0 ? list->raw + list->raw_len : list->raw;
}

bool pcp_option_iter_next(struct pcp_option_iter *it, struct pcp_option *out) {
    if (it->pos == it->end)
        return false;
    struct pcp_rd r = { it->pos, 0, (size_t)(it->end - it->pos) };
    struct pcp_option_core core;
    if (!pcp_option_read(&r, &core))
        return false;
    pcp_option_view(it->pos, &core, out);
    it->pos += r.off;
    return true;
}

/* ---- struct Announce ---------------------------------------------------- */

static void pcp_announce_view(const uint8_t *base,
                              const struct pcp_announce_core *in,
                              struct pcp_announce *out) {
    out->options.raw = pcp_ptr(base, in->options.off);
    out->options.raw_len = in->options.len;
    out->options.items = NULL;
    out->options.count = 0;
}

static pcp_status pcp_announce_write(struct pcp_wr *w,
                                     const struct pcp_announce *in) {
    return pcp_option_list_write(w, &in->options);
}

static size_t pcp_announce_size(const struct pcp_announce *in) {
    return pcp_option_list_size(&in->options);
}

/* ---- struct Map --------------------------------------------------------- */

static void pcp_map_view(const uint8_t *base, const struct pcp_map_core *in,
                         struct pcp_map *out) {
    for (size_t i = 0; i < 12; i++)
        out->nonce[i] = in->nonce[i];
    out->protocol = in->protocol;
    out->internal_port = in->internal_port;
    out->external_port = in->external_port;
    for (size_t i = 0; i < 16; i++)
        out->external_ip[i] = in->external_ip[i];
    out->options.raw = pcp_ptr(base, in->options.off);
    out->options.raw_len = in->options.len;
    out->options.items = NULL;
    out->options.count = 0;
}

static pcp_status pcp_map_write(struct pcp_wr *w, const struct pcp_map *in) {
    PCP_TRY(pcp_wr_raw(w, in->nonce, 12));
    PCP_TRY(pcp_wr_u8(w, in->protocol));
    PCP_TRY(pcp_wr_zero(w, 3));
    PCP_TRY(pcp_wr_u16(w, in->internal_port));
    PCP_TRY(pcp_wr_u16(w, in->external_port));
    PCP_TRY(pcp_wr_raw(w, in->external_ip, 16));
    return pcp_option_list_write(w, &in->options);
}

static size_t pcp_map_size(const struct pcp_map *in) {
    return 36 + pcp_option_list_size(&in->options);
}

/* ---- struct Peer -------------------------------------------------------- */

static void pcp_peer_view(const uint8_t *base, const struct pcp_peer_core *in,
                          struct pcp_peer *out) {
    for (size_t i = 0; i < 12; i++)
        out->nonce[i] = in->nonce[i];
    out->protocol = in->protocol;
    out->internal_port = in->internal_port;
    out->external_port = in->external_port;
    for (size_t i = 0; i < 16; i++)
        out->external_ip[i] = in->external_ip[i];
    out->remote_port = in->remote_port;
    for (size_t i = 0; i < 16; i++)
        out->remote_ip[i] = in->remote_ip[i];
    out->options.raw = pcp_ptr(base, in->options.off);
    out->options.raw_len = in->options.len;
    out->options.items = NULL;
    out->options.count = 0;
}

static pcp_status pcp_peer_write(struct pcp_wr *w, const struct pcp_peer *in) {
    PCP_TRY(pcp_wr_raw(w, in->nonce, 12));
    PCP_TRY(pcp_wr_u8(w, in->protocol));
    PCP_TRY(pcp_wr_zero(w, 3));
    PCP_TRY(pcp_wr_u16(w, in->internal_port));
    PCP_TRY(pcp_wr_u16(w, in->external_port));
    PCP_TRY(pcp_wr_raw(w, in->external_ip, 16));
    PCP_TRY(pcp_wr_u16(w, in->remote_port));
    PCP_TRY(pcp_wr_zero(w, 2));
    PCP_TRY(pcp_wr_raw(w, in->remote_ip, 16));
    return pcp_option_list_write(w, &in->options);
}

static size_t pcp_peer_size(const struct pcp_peer *in) {
    return 56 + pcp_option_list_size(&in->options);
}

/* ---- message Request ---------------------------------------------------- */

static void pcp_request_view(const uint8_t *base,
                             const struct pcp_request_core *in,
                             struct pcp_request *out) {
    out->version = in->version;
    out->opcode = in->opcode;
    out->lifetime = in->lifetime;
    for (size_t i = 0; i < 16; i++)
        out->client_ip[i] = in->client_ip[i];
    switch (in->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        pcp_announce_view(base, &in->body.announce, &out->body.announce);
        break;
    case PCP_OPCODE_MAP:
        pcp_map_view(base, &in->body.map, &out->body.map);
        break;
    case PCP_OPCODE_PEER:
        pcp_peer_view(base, &in->body.peer, &out->body.peer);
        break;
    default:
        out->body.unknown.ptr = pcp_ptr(base, in->body.unknown.off);
        out->body.unknown.len = in->body.unknown.len;
        break;
    }
}

static pcp_status pcp_request_body_write(struct pcp_wr *w,
                                         const struct pcp_request *in) {
    switch (in->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        return pcp_announce_write(w, &in->body.announce);
    case PCP_OPCODE_MAP:
        return pcp_map_write(w, &in->body.map);
    case PCP_OPCODE_PEER:
        return pcp_peer_write(w, &in->body.peer);
    default:
        return pcp_wr_raw(w, in->body.unknown.ptr, in->body.unknown.len);
    }
}

static size_t pcp_request_body_size(const struct pcp_request *in) {
    switch (in->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        return pcp_announce_size(&in->body.announce);
    case PCP_OPCODE_MAP:
        return pcp_map_size(&in->body.map);
    case PCP_OPCODE_PEER:
        return pcp_peer_size(&in->body.peer);
    default:
        return in->body.unknown.len;
    }
}

static pcp_status pcp_request_write(struct pcp_wr *w,
                                    const struct pcp_request *in) {
    PCP_TRY(pcp_wr_u8(w, in->version));
    if (in->opcode > 0x7f)
        return PCP_INVALID;
    PCP_TRY(pcp_wr_u8(w, (uint8_t)(in->opcode)));
    PCP_TRY(pcp_wr_zero(w, 2));
    PCP_TRY(pcp_wr_u32(w, in->lifetime));
    PCP_TRY(pcp_wr_raw(w, in->client_ip, 16));
    return pcp_request_body_write(w, in);
}

static size_t pcp_request_size(const struct pcp_request *in) {
    return 24 + pcp_request_body_size(in);
}

pcp_status pcp_request_decode(struct pcp_request *out, const uint8_t *buf,
                              size_t len) {
    struct pcp_request_core core;
    pcp_status st = pcp_request_core_decode(&core, buf, len);
    if (st == PCP_OK)
        pcp_request_view(buf, &core, out);
    return st;
}

pcp_status pcp_request_encode(const struct pcp_request *in, uint8_t *buf,
                              size_t cap, size_t *written) {
    if (pcp_request_size(in) > PCP_REQUEST_MAX_SIZE)
        return PCP_INVALID;
    struct pcp_wr w = { buf, cap != 0 ? buf + cap : buf };
    PCP_TRY(pcp_request_write(&w, in));
    *written = (size_t)(w.p - buf);
    return PCP_OK;
}

size_t pcp_request_encoded_size(const struct pcp_request *in) {
    return pcp_request_size(in);
}

/* ---- message Response --------------------------------------------------- */

static void pcp_response_view(const uint8_t *base,
                              const struct pcp_response_core *in,
                              struct pcp_response *out) {
    out->version = in->version;
    out->opcode = in->opcode;
    out->result = in->result;
    out->lifetime = in->lifetime;
    out->epoch = in->epoch;
    switch (in->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        pcp_announce_view(base, &in->body.announce, &out->body.announce);
        break;
    case PCP_OPCODE_MAP:
        pcp_map_view(base, &in->body.map, &out->body.map);
        break;
    case PCP_OPCODE_PEER:
        pcp_peer_view(base, &in->body.peer, &out->body.peer);
        break;
    default:
        out->body.unknown.ptr = pcp_ptr(base, in->body.unknown.off);
        out->body.unknown.len = in->body.unknown.len;
        break;
    }
}

static pcp_status pcp_response_body_write(struct pcp_wr *w,
                                          const struct pcp_response *in) {
    switch (in->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        return pcp_announce_write(w, &in->body.announce);
    case PCP_OPCODE_MAP:
        return pcp_map_write(w, &in->body.map);
    case PCP_OPCODE_PEER:
        return pcp_peer_write(w, &in->body.peer);
    default:
        return pcp_wr_raw(w, in->body.unknown.ptr, in->body.unknown.len);
    }
}

static size_t pcp_response_body_size(const struct pcp_response *in) {
    switch (in->opcode) {
    case PCP_OPCODE_ANNOUNCE:
        return pcp_announce_size(&in->body.announce);
    case PCP_OPCODE_MAP:
        return pcp_map_size(&in->body.map);
    case PCP_OPCODE_PEER:
        return pcp_peer_size(&in->body.peer);
    default:
        return in->body.unknown.len;
    }
}

static pcp_status pcp_response_write(struct pcp_wr *w,
                                     const struct pcp_response *in) {
    PCP_TRY(pcp_wr_u8(w, in->version));
    if (in->opcode > 0x7f)
        return PCP_INVALID;
    PCP_TRY(pcp_wr_u8(w, (uint8_t)(0x80 | in->opcode)));
    PCP_TRY(pcp_wr_zero(w, 1));
    PCP_TRY(pcp_wr_u8(w, in->result));
    PCP_TRY(pcp_wr_u32(w, in->lifetime));
    PCP_TRY(pcp_wr_u32(w, in->epoch));
    PCP_TRY(pcp_wr_zero(w, 12));
    return pcp_response_body_write(w, in);
}

static size_t pcp_response_size(const struct pcp_response *in) {
    return 24 + pcp_response_body_size(in);
}

pcp_status pcp_response_decode(struct pcp_response *out, const uint8_t *buf,
                               size_t len) {
    struct pcp_response_core core;
    pcp_status st = pcp_response_core_decode(&core, buf, len);
    if (st == PCP_OK)
        pcp_response_view(buf, &core, out);
    return st;
}

pcp_status pcp_response_encode(const struct pcp_response *in, uint8_t *buf,
                               size_t cap, size_t *written) {
    if (pcp_response_size(in) > PCP_RESPONSE_MAX_SIZE)
        return PCP_INVALID;
    struct pcp_wr w = { buf, cap != 0 ? buf + cap : buf };
    PCP_TRY(pcp_response_write(&w, in));
    *written = (size_t)(w.p - buf);
    return PCP_OK;
}

size_t pcp_response_encoded_size(const struct pcp_response *in) {
    return pcp_response_size(in);
}
