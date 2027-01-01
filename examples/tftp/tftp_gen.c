/* Generated from tftp.pkt -- do not edit. */
#include "tftp_core.h"

/* ---- wire primitives ---------------------------------------------------- */

/* base + off, without adding to a null base. */
static const uint8_t *tftp_ptr(const uint8_t *base, size_t off) {
    return off != 0 ? base + off : base;
}

/* ---- struct Option ------------------------------------------------------ */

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
    struct tftp_mark mark;
    TFTP_TRY(tftp_option_name_begin(w, in, &mark));
    TFTP_TRY(tftp_wr_raw(w, in->name.ptr, in->name.len));
    TFTP_TRY(tftp_option_name_end(w, in, &mark));
    TFTP_TRY(tftp_option_value_begin(w, in, &mark));
    TFTP_TRY(tftp_wr_raw(w, in->value.ptr, in->value.len));
    TFTP_TRY(tftp_option_value_end(w, in, &mark));
    return TFTP_OK;
}

static size_t tftp_option_size(const struct tftp_option *in) {
    return tftp_cstr_size(&in->name) + tftp_cstr_size(&in->value);
}

/* ---- Option[..] --------------------------------------------------------- */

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
    struct tftp_mark mark;
    TFTP_TRY(tftp_request_filename_begin(w, in, &mark));
    TFTP_TRY(tftp_wr_raw(w, in->filename.ptr, in->filename.len));
    TFTP_TRY(tftp_request_filename_end(w, in, &mark));
    TFTP_TRY(tftp_request_mode_begin(w, in, &mark));
    TFTP_TRY(tftp_wr_raw(w, in->mode.ptr, in->mode.len));
    TFTP_TRY(tftp_request_mode_end(w, in, &mark));
    TFTP_TRY(tftp_request_options_begin(w, in, &mark));
    TFTP_TRY(tftp_option_list_write(w, &in->options));
    TFTP_TRY(tftp_request_options_end(w, in, &mark));
    return TFTP_OK;
}

static size_t tftp_request_size(const struct tftp_request *in) {
    return tftp_cstr_size(&in->filename)
         + tftp_cstr_size(&in->mode)
         + tftp_option_list_size(&in->options);
}

/* ---- struct Data -------------------------------------------------------- */

static void tftp_data_view(const uint8_t *base,
                           const struct tftp_data_core *in,
                           struct tftp_data *out) {
    out->block = in->block;
    out->data.ptr = tftp_ptr(base, in->data.off);
    out->data.len = in->data.len;
}

static tftp_status tftp_data_write(struct tftp_wr *w,
                                   const struct tftp_data *in) {
    struct tftp_mark mark;
    TFTP_TRY(tftp_data_data_begin(w, in, &mark));
    TFTP_TRY(tftp_wr_raw(w, in->data.ptr, in->data.len));
    TFTP_TRY(tftp_data_data_end(w, in, &mark));
    return TFTP_OK;
}

static size_t tftp_data_size(const struct tftp_data *in) {
    return 2 + in->data.len;
}

/* ---- struct Ack --------------------------------------------------------- */

static size_t tftp_ack_size(const struct tftp_ack *in) {
    (void)in;
    return 2;
}

/* ---- struct Error ------------------------------------------------------- */

static void tftp_error_view(const uint8_t *base,
                            const struct tftp_error_core *in,
                            struct tftp_error *out) {
    out->code = in->code;
    out->message.ptr = (const char *)tftp_ptr(base, in->message.off);
    out->message.len = in->message.len;
}

static tftp_status tftp_error_write(struct tftp_wr *w,
                                    const struct tftp_error *in) {
    struct tftp_mark mark;
    TFTP_TRY(tftp_error_message_begin(w, in, &mark));
    TFTP_TRY(tftp_wr_raw(w, in->message.ptr, in->message.len));
    TFTP_TRY(tftp_error_message_end(w, in, &mark));
    return TFTP_OK;
}

static size_t tftp_error_size(const struct tftp_error *in) {
    return 2 + tftp_cstr_size(&in->message);
}

/* ---- struct Oack -------------------------------------------------------- */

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
    struct tftp_mark mark;
    TFTP_TRY(tftp_oack_options_begin(w, in, &mark));
    TFTP_TRY(tftp_option_list_write(w, &in->options));
    TFTP_TRY(tftp_oack_options_end(w, in, &mark));
    return TFTP_OK;
}

static size_t tftp_oack_size(const struct tftp_oack *in) {
    return tftp_option_list_size(&in->options);
}

/* ---- message Packet ----------------------------------------------------- */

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

static tftp_status tftp_packet_write(struct tftp_wr *w,
                                     const struct tftp_packet *in) {
    struct tftp_mark mark;
    TFTP_TRY(tftp_packet_body_begin(w, in, &mark));
    TFTP_TRY(tftp_packet_body_write(w, in));
    TFTP_TRY(tftp_packet_body_end(w, in, &mark));
    return TFTP_OK;
}

static size_t tftp_packet_size(const struct tftp_packet *in) {
    return 2 + tftp_packet_body_size(in);
}

tftp_status tftp_packet_decode(struct tftp_packet *out, const uint8_t *buf,
                               size_t len) {
    struct tftp_packet_core core;
    tftp_status st = tftp_packet_core_decode(&core, buf, len);
    if (st == TFTP_OK)
        tftp_packet_view(buf, &core, out);
    return st;
}

tftp_status tftp_packet_encode(const struct tftp_packet *in, uint8_t *buf,
                               size_t cap, size_t *written) {
    struct tftp_wr w = { buf, 0, cap };
    TFTP_TRY(tftp_packet_write(&w, in));
    *written = w.off;
    return TFTP_OK;
}

size_t tftp_packet_encoded_size(const struct tftp_packet *in) {
    return tftp_packet_size(in);
}
