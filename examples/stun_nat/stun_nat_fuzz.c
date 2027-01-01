/* Generated from stun_nat.pkt -- do not edit.
 *
 * libFuzzer harness for the code in stun_nat_gen.c. Each input is used twice:
 * as a packet to decode (decode_<message>), and as a recipe for building
 * a valid message to encode (encode_<message>).
 *
 *   clang -std=c23 -g -fsanitize=fuzzer,address,undefined \
 *       stun_nat_fuzz.c stun_nat_gen.c -o stun_nat_fuzz
 */
#include <stdlib.h>
#include <string.h>

#include "stun_nat_gen.h"

/* Recipe input: choices are read from [p, end); past the end, they are 0. */
struct src {
    const uint8_t *p;
    const uint8_t *end;
};

static uint8_t take_u8(struct src *in) {
    return in->p < in->end ? *in->p++ : 0;
}

static uint32_t take_u32(struct src *in) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++)
        v = v << 8 | take_u8(in);
    return v;
}

static volatile uint8_t sink;

static void walk_bytes(const struct stun_bytes *v) {
    if (v->len != 0)
        sink = v->ptr[v->len - 1];
}

/* A view into the recipe itself: up to max bytes, as many as remain. */
static void take_bytes(struct src *in, struct stun_bytes *v, size_t max) {
    size_t n = (size_t)take_u8(in) << 8 | take_u8(in);
    size_t left = (size_t)(in->end - in->p);
    n = n % (max < SIZE_MAX ? max + 1 : SIZE_MAX);
    v->len = n < left ? n : left;
    v->ptr = in->p;
    in->p += v->len;
}

static void walk_change_request(const struct stun_nat_change_request *v) {
    (void)v;
}

static void walk_response_port(const struct stun_nat_response_port *v) {
    (void)v;
}

static void walk_padding(const struct stun_nat_padding *v) {
    walk_bytes(&v->bytes);
}

static void build_change_request(struct src *in,
                                 struct stun_nat_change_request *v) {
    v->change_ip = (uint8_t)(take_u32(in) & 0x1);
    v->change_port = (uint8_t)(take_u32(in) & 0x1);
}

static void build_response_port(struct src *in,
                                struct stun_nat_response_port *v) {
    v->port = (uint16_t)(take_u32(in) & 0xffff);
}

static void build_padding(struct src *in, struct stun_nat_padding *v) {
    take_bytes(in, &v->bytes, SIZE_MAX);
}

/* ChangeRequest has reserved fields or padding, which decode ignores and
 * encode writes as zeros, so the first encode may differ from the
 * input there. It must still have the same length, decode again, and
 * encode to identical bytes. */
static void decode_change_request(const uint8_t *buf, size_t size) {
    struct stun_nat_change_request msg;
    if (stun_nat_change_request_decode(&msg, buf, size) != STUN_OK)
        return;
    walk_change_request(&msg);
    if (stun_nat_change_request_encoded_size(&msg) != size)
        abort();
    uint8_t *a = malloc(size != 0 ? size : 1);
    uint8_t *b = malloc(size != 0 ? size : 1);
    size_t n = 0;
    if (stun_nat_change_request_encode(&msg, a, size, &n) != STUN_OK ||
        n != size)
        abort();
    if (size != 0 &&
        stun_nat_change_request_encode(&msg, b, size - 1, &n) != STUN_NOSPACE)
        abort();
    struct stun_nat_change_request again;
    if (stun_nat_change_request_decode(&again, a, size) != STUN_OK)
        abort();
    if (stun_nat_change_request_encode(&again, b, size, &n) != STUN_OK ||
        n != size || memcmp(a, b, size) != 0)
        abort();
    free(a);
    free(b);
}

/* Build a valid ChangeRequest from the input, then encode it: it must take
 * exactly encoded_size bytes, decode, and encode to identical bytes. */
static void encode_change_request(const uint8_t *data, size_t len) {
    struct src in = { data, data + len };
    struct stun_nat_change_request msg = {};
    build_change_request(&in, &msg);
    size_t size = stun_nat_change_request_encoded_size(&msg);
    size_t n = 0;
    if (size > STUN_NAT_CHANGE_REQUEST_MAX_SIZE) {
        if (stun_nat_change_request_encode(&msg, NULL, 0, &n) != STUN_INVALID)
            abort();
        return;
    }
    uint8_t *a = malloc(size != 0 ? size : 1);
    uint8_t *b = malloc(size != 0 ? size : 1);
    if (stun_nat_change_request_encode(&msg, a, size, &n) != STUN_OK ||
        n != size)
        abort();
    struct stun_nat_change_request back;
    if (stun_nat_change_request_decode(&back, a, size) != STUN_OK)
        abort();
    if (stun_nat_change_request_encode(&back, b, size, &n) != STUN_OK ||
        n != size || memcmp(a, b, size) != 0)
        abort();
    free(a);
    free(b);
}

/* ResponsePort has reserved fields or padding, which decode ignores and
 * encode writes as zeros, so the first encode may differ from the
 * input there. It must still have the same length, decode again, and
 * encode to identical bytes. */
static void decode_response_port(const uint8_t *buf, size_t size) {
    struct stun_nat_response_port msg;
    if (stun_nat_response_port_decode(&msg, buf, size) != STUN_OK)
        return;
    walk_response_port(&msg);
    if (stun_nat_response_port_encoded_size(&msg) != size)
        abort();
    uint8_t *a = malloc(size != 0 ? size : 1);
    uint8_t *b = malloc(size != 0 ? size : 1);
    size_t n = 0;
    if (stun_nat_response_port_encode(&msg, a, size, &n) != STUN_OK ||
        n != size)
        abort();
    if (size != 0 &&
        stun_nat_response_port_encode(&msg, b, size - 1, &n) != STUN_NOSPACE)
        abort();
    struct stun_nat_response_port again;
    if (stun_nat_response_port_decode(&again, a, size) != STUN_OK)
        abort();
    if (stun_nat_response_port_encode(&again, b, size, &n) != STUN_OK ||
        n != size || memcmp(a, b, size) != 0)
        abort();
    free(a);
    free(b);
}

/* Build a valid ResponsePort from the input, then encode it: it must take
 * exactly encoded_size bytes, decode, and encode to identical bytes. */
static void encode_response_port(const uint8_t *data, size_t len) {
    struct src in = { data, data + len };
    struct stun_nat_response_port msg = {};
    build_response_port(&in, &msg);
    size_t size = stun_nat_response_port_encoded_size(&msg);
    size_t n = 0;
    if (size > STUN_NAT_RESPONSE_PORT_MAX_SIZE) {
        if (stun_nat_response_port_encode(&msg, NULL, 0, &n) != STUN_INVALID)
            abort();
        return;
    }
    uint8_t *a = malloc(size != 0 ? size : 1);
    uint8_t *b = malloc(size != 0 ? size : 1);
    if (stun_nat_response_port_encode(&msg, a, size, &n) != STUN_OK ||
        n != size)
        abort();
    struct stun_nat_response_port back;
    if (stun_nat_response_port_decode(&back, a, size) != STUN_OK)
        abort();
    if (stun_nat_response_port_encode(&back, b, size, &n) != STUN_OK ||
        n != size || memcmp(a, b, size) != 0)
        abort();
    free(a);
    free(b);
}

/* Decode then encode must give back the input exactly. */
static void decode_padding(const uint8_t *buf, size_t size) {
    struct stun_nat_padding msg;
    if (stun_nat_padding_decode(&msg, buf, size) != STUN_OK)
        return;
    walk_padding(&msg);
    if (stun_nat_padding_encoded_size(&msg) != size)
        abort();
    uint8_t *a = malloc(size != 0 ? size : 1);
    uint8_t *b = malloc(size != 0 ? size : 1);
    size_t n = 0;
    if (stun_nat_padding_encode(&msg, a, size, &n) != STUN_OK || n != size)
        abort();
    if (size != 0 &&
        stun_nat_padding_encode(&msg, b, size - 1, &n) != STUN_NOSPACE)
        abort();
    if (memcmp(a, buf, size) != 0)
        abort();
    free(a);
    free(b);
}

/* Build a valid Padding from the input, then encode it: it must take
 * exactly encoded_size bytes, decode, and encode to identical bytes. */
static void encode_padding(const uint8_t *data, size_t len) {
    struct src in = { data, data + len };
    struct stun_nat_padding msg = {};
    build_padding(&in, &msg);
    size_t size = stun_nat_padding_encoded_size(&msg);
    size_t n = 0;
    uint8_t *a = malloc(size != 0 ? size : 1);
    uint8_t *b = malloc(size != 0 ? size : 1);
    if (stun_nat_padding_encode(&msg, a, size, &n) != STUN_OK || n != size)
        abort();
    struct stun_nat_padding back;
    if (stun_nat_padding_decode(&back, a, size) != STUN_OK)
        abort();
    if (stun_nat_padding_encode(&back, b, size, &n) != STUN_OK || n != size ||
        memcmp(a, b, size) != 0)
        abort();
    free(a);
    free(b);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    /* An exact-size heap copy, so ASan catches any overread. */
    uint8_t *buf = malloc(size != 0 ? size : 1);
    if (size != 0)
        memcpy(buf, data, size);
    decode_change_request(buf, size);
    encode_change_request(buf, size);
    decode_response_port(buf, size);
    encode_response_port(buf, size);
    decode_padding(buf, size);
    encode_padding(buf, size);
    free(buf);
    return 0;
}
