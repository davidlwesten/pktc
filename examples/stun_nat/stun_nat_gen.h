/* Generated from stun_nat.pkt -- do not edit. */
#ifndef STUN_NAT_GEN_H
#define STUN_NAT_GEN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "stun_gen.h"

/* Values added to enum AttributeType. */
constexpr enum stun_attribute_type STUN_NAT_ATTRIBUTE_TYPE_CHANGE_REQUEST =
    (enum stun_attribute_type)3;
constexpr enum stun_attribute_type STUN_NAT_ATTRIBUTE_TYPE_PADDING =
    (enum stun_attribute_type)38;
constexpr enum stun_attribute_type STUN_NAT_ATTRIBUTE_TYPE_RESPONSE_PORT =
    (enum stun_attribute_type)39;
constexpr enum stun_attribute_type STUN_NAT_ATTRIBUTE_TYPE_RESPONSE_ORIGIN =
    (enum stun_attribute_type)32811;
constexpr enum stun_attribute_type STUN_NAT_ATTRIBUTE_TYPE_OTHER_ADDRESS =
    (enum stun_attribute_type)32812;

/* message ChangeRequest { _: u29; change_ip: u1; change_port: u1; _: u1; } */
struct stun_nat_change_request {
    uint8_t change_ip;
    uint8_t change_port;
};

/* Size limits of an encoded ChangeRequest, in bytes. */
constexpr size_t STUN_NAT_CHANGE_REQUEST_MIN_SIZE = 4;
constexpr size_t STUN_NAT_CHANGE_REQUEST_MAX_SIZE = 4;

/* message ResponsePort { port: u16; _: u16; } */
struct stun_nat_response_port {
    uint16_t port;
};

/* Size limits of an encoded ResponsePort, in bytes. */
constexpr size_t STUN_NAT_RESPONSE_PORT_MIN_SIZE = 4;
constexpr size_t STUN_NAT_RESPONSE_PORT_MAX_SIZE = 4;

/* message Padding { bytes: u8[..]; } */
struct stun_nat_padding {
    struct stun_bytes bytes;
};

/* Size limits of an encoded Padding, in bytes. */
constexpr size_t STUN_NAT_PADDING_MIN_SIZE = 0;

/* Decode one ChangeRequest. Views in *out borrow buf: keep buf alive and
 * unchanged while using them. */
stun_status stun_nat_change_request_decode(struct stun_nat_change_request *out,
                                           const uint8_t *buf, size_t len);

/* Encode into buf[0..cap). On STUN_OK, *written is the encoded length.
 * Views in *in must not overlap buf. */
stun_status stun_nat_change_request_encode(
    const struct stun_nat_change_request *in, uint8_t *buf, size_t cap,
    size_t *written);

/* Exact number of bytes stun_nat_change_request_encode will write, if it
 * succeeds. */
size_t stun_nat_change_request_encoded_size(
    const struct stun_nat_change_request *in);

/* Decode one ResponsePort. Views in *out borrow buf: keep buf alive and
 * unchanged while using them. */
stun_status stun_nat_response_port_decode(struct stun_nat_response_port *out,
                                          const uint8_t *buf, size_t len);

/* Encode into buf[0..cap). On STUN_OK, *written is the encoded length.
 * Views in *in must not overlap buf. */
stun_status stun_nat_response_port_encode(
    const struct stun_nat_response_port *in, uint8_t *buf, size_t cap,
    size_t *written);

/* Exact number of bytes stun_nat_response_port_encode will write, if it
 * succeeds. */
size_t stun_nat_response_port_encoded_size(
    const struct stun_nat_response_port *in);

/* Decode one Padding. Views in *out borrow buf: keep buf alive and
 * unchanged while using them. */
stun_status stun_nat_padding_decode(struct stun_nat_padding *out,
                                    const uint8_t *buf, size_t len);

/* Encode into buf[0..cap). On STUN_OK, *written is the encoded length.
 * Views in *in must not overlap buf. */
stun_status stun_nat_padding_encode(const struct stun_nat_padding *in,
                                    uint8_t *buf, size_t cap, size_t *written);

/* Exact number of bytes stun_nat_padding_encode will write, if it succeeds. */
size_t stun_nat_padding_encoded_size(const struct stun_nat_padding *in);

#endif
