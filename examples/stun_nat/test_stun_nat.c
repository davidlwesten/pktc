/* Tests for the RFC 5780 attributes, on the STUN codec they extend: a
 * request built with both codecs' writers on one cursor, then decoded
 * with STUN's decoder and each value with its own. */
#include <stdio.h>
#include <string.h>

#include "stun_nat_core.h"

static int failures;

#define CHECK(cond)                                                  \
    do {                                                             \
        if (!(cond)) {                                               \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, \
                    #cond);                                          \
            failures++;                                              \
        }                                                            \
    } while (0)

static const uint8_t TXID[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };

/* A Binding request asking for the answer from the other address and
 * port, sent to port 4242. */
static const uint8_t REQUEST[] = {
    0x00, 0x01, 0x00, 0x10, 0x21, 0x12, 0xa4, 0x42,
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
    0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x00, 0x06,   /* CHANGE-REQUEST */
    0x00, 0x27, 0x00, 0x04, 0x10, 0x92, 0x00, 0x00,   /* RESPONSE-PORT */
};

static void test_build_request(void) {
    uint8_t buf[64];
    struct stun_wr w = { buf, 0, sizeof buf };
    struct stun_message msg = { .type = STUN_TYPE_BINDING_REQUEST };
    memcpy(msg.transaction_id, TXID, sizeof TXID);
    struct stun_mark all, value;

    CHECK(stun_message_attributes_begin(&w, &msg, &all) == STUN_OK);
    struct stun_attribute change = {
        .type = STUN_NAT_ATTRIBUTE_TYPE_CHANGE_REQUEST,
    };
    struct stun_nat_change_request flags = { .change_ip = 1,
                                             .change_port = 1 };
    CHECK(stun_attribute_value_begin(&w, &change, &value) == STUN_OK);
    CHECK(stun_nat_change_request_write(&w, &flags) == STUN_OK);
    CHECK(stun_attribute_value_end(&w, &change, &value) == STUN_OK);
    struct stun_attribute port = {
        .type = STUN_NAT_ATTRIBUTE_TYPE_RESPONSE_PORT,
    };
    struct stun_nat_response_port to = { .port = 4242 };
    CHECK(stun_attribute_value_begin(&w, &port, &value) == STUN_OK);
    CHECK(stun_nat_response_port_write(&w, &to) == STUN_OK);
    CHECK(stun_attribute_value_end(&w, &port, &value) == STUN_OK);
    CHECK(stun_message_attributes_end(&w, &msg, &all) == STUN_OK);

    CHECK(w.off == sizeof REQUEST);
    CHECK(memcmp(buf, REQUEST, sizeof REQUEST) == 0);
}

static void test_decode_request(void) {
    struct stun_message msg;
    CHECK(stun_message_decode(&msg, REQUEST, sizeof REQUEST) == STUN_OK);
    struct stun_attribute_iter it;
    struct stun_attribute a;
    int seen = 0;
    stun_attribute_iter_init(&it, &msg.attributes);
    while (stun_attribute_iter_next(&it, &a)) {
        if (a.type == STUN_NAT_ATTRIBUTE_TYPE_CHANGE_REQUEST) {
            struct stun_nat_change_request c;
            CHECK(stun_nat_change_request_decode(&c, a.value.ptr,
                                                 a.value.len) == STUN_OK);
            CHECK(c.change_ip == 1 && c.change_port == 1);
            seen++;
        } else if (a.type == STUN_NAT_ATTRIBUTE_TYPE_RESPONSE_PORT) {
            struct stun_nat_response_port p;
            CHECK(stun_nat_response_port_decode(&p, a.value.ptr,
                                                a.value.len) == STUN_OK);
            CHECK(p.port == 4242);
            seen++;
        }
    }
    CHECK(seen == 2);
}

/* RESPONSE-ORIGIN is a STUN Address, written and read with STUN's code. */
static void test_response_origin(void) {
    uint8_t buf[32];
    struct stun_wr w = { buf, 0, sizeof buf };
    struct stun_attribute origin = {
        .type = STUN_NAT_ATTRIBUTE_TYPE_RESPONSE_ORIGIN,
    };
    struct stun_address from = { .family = STUN_FAMILY_IPV4, .port = 3478,
                                 .address.ipv4 = { { 192, 0, 2, 1 } } };
    struct stun_mark value;
    CHECK(stun_attribute_value_begin(&w, &origin, &value) == STUN_OK);
    CHECK(stun_address_write(&w, &from) == STUN_OK);
    CHECK(stun_attribute_value_end(&w, &origin, &value) == STUN_OK);
    static const uint8_t want[] = { 0x80, 0x2b, 0x00, 0x08, 0x00, 0x01,
                                    0x0d, 0x96, 192, 0, 2, 1 };
    CHECK(w.off == sizeof want && memcmp(buf, want, sizeof want) == 0);

    struct stun_address back;
    CHECK(stun_address_decode(&back, buf + 4, 8) == STUN_OK);
    CHECK(back.port == 3478 && back.address.ipv4.addr[3] == 1);
}

static void test_values(void) {
    /* other bits of CHANGE-REQUEST are ignored, and written as zero */
    static const uint8_t lax[] = { 0xff, 0xff, 0xff, 0xfb };
    struct stun_nat_change_request c;
    CHECK(stun_nat_change_request_decode(&c, lax, sizeof lax) == STUN_OK);
    CHECK(c.change_ip == 0 && c.change_port == 1);
    uint8_t out[4];
    size_t n;
    CHECK(stun_nat_change_request_encode(&c, out, sizeof out, &n) == STUN_OK);
    CHECK(n == 4 && out[0] == 0 && out[3] == 0x02);
    CHECK(stun_nat_change_request_decode(&c, lax, 3) == STUN_INVALID);

    static const uint8_t pad[] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    struct stun_nat_padding p;
    CHECK(stun_nat_padding_decode(&p, pad, sizeof pad) == STUN_OK);
    CHECK(p.bytes.ptr == pad && p.bytes.len == 8);
}

int main(void) {
    test_build_request();
    test_decode_request();
    test_response_origin();
    test_values();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    puts("ok");
    return 0;
}
