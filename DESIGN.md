# pktc design

pktc is a packet compiler. It reads a small schema describing the wire format
of a simple network protocol and generates dependency-free C23 code that
encodes and decodes it, in a sans-io style: the generated code only turns
bytes into structs and structs into bytes, and never does I/O itself.

## Scope

Target protocols are small, fixed, RFC-defined protocols such as TFTP
(RFC 1350, options per RFC 2347), PCP (RFC 6887), NTP (RFC 5905, control
messages per RFC 9327) and STUN (RFC 8489). All four are in `examples/`.

pktc is deliberately not general-purpose. Most of protobuf's weight comes
from schema evolution (field numbers, unknown fields, optional presence,
varints, reflection, a runtime). For these protocols the RFC is the schema
and it does not change, so pktc has none of that.

**Rule for adding features:** a construct goes into the language only when
a real protocol on the target list needs it. Anything unusual about the
wire format (DNS name compression, say) goes through an escape hatch, where
generated code calls a hand-written function for that field, instead of
growing the language. No target protocol has needed one yet, so it is not
designed.

**Values computed from other values or bytes are the caller's job, not
wire format.** STUN looked like it would need the escape hatch, but its
oddities sit above the codec. XOR-MAPPED-ADDRESS has MAPPED-ADDRESS's
layout with the port and address XORed by the cookie and transaction ID:
decode it, then XOR. FINGERPRINT (CRC-32) and MESSAGE-INTEGRITY (HMAC) are
computed over the encoded bytes before them: decode and check, or encode
with a placeholder and patch it. `examples/stun/test_stun.c` does both.

## Schema language

The feature set, derived from TFTP and PCP:

| Construct | Syntax | Needed by |
|---|---|---|
| Big-endian integers u1..u32 | `block: u16;`, `id: u24;` | both |
| Signed integers i1..i32 | `poll: i8;` | NTP (log2 intervals) |
| Bitfields | `r: u1; opcode: Opcode;` (enum on `u7`) | PCP (R bit + 7-bit opcode) |
| Constant fields | `r: u1 = 0;` | PCP (R bit) |
| Reserved fields | `_: u24;`, `_: u8[12];` | PCP |
| Named constants | `const SERVER_PORT: u16 = 5351;` | PCP (version, ports) |
| Declared maximum size | `message Request max 1100 { ... }` | PCP (1100 bytes) |
| Fixed integer arrays | `nonce: u8[12];`, `words: u16[3];` | PCP (addresses, nonce) |
| Switch on a tag field | `body: switch (opcode) { RRQ, WRQ => Request, ... };` | both |
| NUL-terminated string | `filename: cstr;` | TFTP |
| Length from an earlier field | `len: u16; data: u8[len];` | PCP options |
| List filling a byte length | `len: u16; attrs: Attribute[len];` | STUN |
| Rest of message | `data: u8[..];` | TFTP DATA |
| Repeat until end of message | `options: Option[..];` | both |
| Padding after a sized field | `data: u8[len] pad 4;` | PCP, STUN, NTP control |

`message` declares a top-level packet; `struct` declares a reusable group of
fields. An `enum Name : u16 { A = 1, ... }` names tag and code values; its
base can be any width from `u1` to `u32`.

**Integers and bitfields.** `uN` is an N-bit big-endian unsigned integer,
for N from 1 to 32, and `iN` is the same in two's complement. Consecutive
integer and enum fields are packed MSB-first
into a group, which is read as one big-endian integer and split into its
fields. A group ends on the first byte boundary and may span at most 32
bits. A plain `u16` is simply a group of one field, and `u24` needs no
special case. In C each field gets the smallest `uintN_t` (`intN_t`)
that holds it, or its enum type. Encode returns `INVALID` for a value
out of range for its field rather than truncate it. Enum bases, length
fields, constant and reserved fields are unsigned only.

**Constant and reserved fields have no C member.** `r: u1 = 0;` must
equal 0: decode returns `INVALID` otherwise, and encode writes 0. The name
is documentation only. `_: u24;` (or `_: u8[12];`) is reserved: ignored on
decode, written as zeros on encode. Only check a value with a constant
when a mismatch should drop the message. PCP's R bit is a constant, but
its version is a plain field, because a server must answer an unknown
version with `UNSUPP_VERSION` rather than drop it. The caller compares it
against `const VERSION: u8 = 2;`.

**Fixed arrays are copied into the C struct** (`uint8_t nonce[12]`,
`uint16_t words[3]`), so callers fill them in directly. Elements are
`u8`, `u16` or `u32`, converted to host order.

**Padding belongs to a field.** `data: u8[len] pad 4;` is followed by
zeros up to a multiple of 4 bytes of data; the length field counts the
data only. Padding is ignored on decode and written as zeros. This is how
every target RFC words it (PCP option data, STUN attribute values, NTP
control data). An earlier `pad(n);` statement aligned to a multiple of n
counted from the start of the enclosing struct. NTP broke it: its
control message struct starts at byte 1 of the packet (after the mode
byte), so counting from the struct gave the wrong boundary. Counting from
the start of the message would have made a struct's encoding depend on
where it sits, and list iterators decode each element on its own. Padding
measured from the field depends on nothing else. Only `u8[len]` can be
padded; fixed-size alignment is just a reserved field (`_: u8[3];`).

**Length fields are derived, not set.** In `len: u16; data: u8[len];`,
naming `len` as the array's length is the whole declaration: decode reads
`len` and takes that many bytes as `data`; encode writes `data.len` into
`len`, so the two can never disagree. The caller never sets `len`. A
length is always a plain byte count, which is why only `u8[len]` is
allowed for integer arrays. Lengths in other units (4-byte words, counts
including a header) would need expressions and go through the escape hatch.

**`S[len]` is a list of structs filling exactly `len` bytes** (STUN's
header length covers its attributes). Decode fences off `len` bytes and
fails unless they hold a whole number of elements; encode measures the
list and writes its size into `len`. Like `u8[len]`, it need not be last:
the length says where it ends. `[n]` therefore always means a byte
count. Lists with an element count (DNS's `qdcount`) would need their own
syntax. An earlier draft
spelled this `len: u16 = sizeof(data)`; it was dropped because it repeated
what `u8[len]` already says, and C's `sizeof` suggested the wrong meaning.

**Message sizes.** Every message gets a generated
`<PROTO>_<MSG>_MIN_SIZE` (a `constexpr size_t`), which is always computable. It also gets
`<PROTO>_<MSG>_MAX_SIZE` when a maximum is known, for sizing receive
buffers. A maximum is known in two ways:

| Message | `max` | `_MAX_SIZE` | Enforced |
|---|---|---|---|
| bounded by its fields (STUN Address: 20; STUN Message: 65,555, from its 16-bit length) | no | computed | not needed |
| unbounded, RFC states a limit (PCP: 1100) | yes | declared value | decode `INVALID`, encode refuses |
| unbounded, no fixed limit (TFTP, NTP) | no | none | no |

`max` is optional. The checker rejects a `max` below the computed minimum
(no valid message could fit) and a `max` at or above a computed maximum
(it could never apply). TFTP declares no `max`: its limit depends on the
negotiated `blksize`, which is session state, not wire format. Callers
without a `_MAX_SIZE` use the transport's limit (65,507 bytes for UDP).

**Named constants.** `const SERVER_PORT: u16 = 5351;` generates
`constexpr uint16_t <PROTO>_SERVER_PORT = 5351;`, for protocol numbers
callers need, such as ports and versions. The type is `u1..u32` and the
checker verifies the value fits (NTP's `const VERSION: u3 = 4;` matches
its 3-bit field). The value keeps its spelling, so `0x2112A442` stays hex.

**Constants are C23 `constexpr` objects, not `#define`s:** they have a
type, follow C scoping, and show up in a debugger. A file-scope
`constexpr` has internal linkage, so each file including the header gets
its own copy without a multiple-definition error. They work in array
sizes, `static_assert`, `case` labels and static initializers; the one
loss is the preprocessor (`#if PCP_SERVER_PORT == ...` does not see
them). A constant gets its type from the schema rather than from its
value: inferring would have made NTP's port 123 a `uint8_t`. The only
macros left are the include guard, `<PROTO>_CSTR(s)` (which takes a
string literal), and `CHECK`/`TRY` inside the `.c` file.

**Deferred until a target protocol needs them:**
- *Count-prefixed arrays.* DNS counts questions with a header field. Since
  `[n]` means bytes (see `S[len]`), a count needs a different spelling,
  such as `Question[count qdcount]`. Design it with DNS.
- *Length-prefixed strings.* On the wire these are `u8[len]`. A string
  type would only change the C type to `const char *`, and unlike `cstr`
  it still would not be NUL-terminated.
- *Inline prefix syntax* such as `data: u8[u16]` for a length placed
  immediately before. The two-field form must stay, because many protocols
  put the length elsewhere, so add this only if schemas get noisy without it.

Not supported: little-endian, varints, checksums, arbitrary expressions,
length fields that cover anything but one array, optional fields,
versioning, empty structs.

See `examples/*/*.pkt` and `tests/syntax.pkt`.

**Schema files end in `.pkt`.** This is a convention only: pktc accepts any
file name, and output names come from the `protocol` declaration (see
`--name` under "Compiler pipeline" for overriding them). `.schema`
was too generic: OpenLDAP and many SQL and JSON tools use it, so editors
and GitHub could not tell the formats apart. `.pktc` was the collision-free
alternative. `.pkt` was chosen for being shorter and reading naturally
(`pktc stun.pkt`), even though Cisco Packet Tracer also uses it: those
files are binary, so only desktop file associations are affected.

## Generated C

`examples/<proto>/` holds generated code (`<proto>_gen.h`,
`<proto>_core.h`, `<proto>_gen.c`) next to its schema, tests and fuzz harness. The TFTP code
started as a hand-written target for the emitter.

- **A `message` is anything decoded from a buffer of its own,** not only a
  whole packet. Containers whose values have their own layout (STUN
  attributes) declare those layouts as messages (`message Address`) and
  the caller decodes a value view with them:
  `stun_address_decode(&a, attr.value.ptr, attr.value.len)`. This keeps
  the container generic: unknown attribute types still decode, as bytes.

- **One C struct per schema struct, and a tagged union per `switch`.** The C
  mirrors the schema directly. Schema arms that share a type share a union
  member (RRQ and WRQ both use `request`).
- **C names come from schema names by a fixed rule; the generator never
  invents them.** Types become `<proto>_<snake_case>` (`Oack` →
  `tftp_oack`), and a union member is the snake_case name of its arm's type
  (`body.oack`). Choose the schema name to get the C name you want.
- **Views, not copies.** Variable-length fields are pointer + length into the
  decode buffer. The decoded struct borrows the buffer, which must stay alive
  and unchanged while the struct is used. Decoding allocates nothing.
  - `cstr`: decode checks the NUL is inside the buffer, so `ptr` is also a
    valid C string; `len` excludes the terminator. Encode writes the NUL from
    `len`, so the caller's `ptr` needn't be NUL-terminated.
  - `u8[..]` and `u8[len]`: `{ const uint8_t *ptr; size_t len; }`.
  - Lists of structs (`Option[..]`) become a view plus an iterator.
  - Fixed arrays are the exception: they are copied (see above). A view
    into a buffer of `u16` elements could not be a typed pointer, because
    of byte order, alignment and strict aliasing; if variable-length
    arrays of wider elements are ever added, they need a `_get(i)`
    accessor instead.
- **Scalars are decoded into the struct** with byte-by-byte shifts. Never cast
  a packed struct over the buffer.
- **Enums are C23 fixed-type enums** (`enum tftp_opcode : uint16_t`). This
  gives a guaranteed size and `-Wswitch` warnings for missing cases. A
  fixed-type enum can hold any value of its base type, so the enum type does
  no validation by itself. The generated code targets C23 with no
  pre-C23 fallback.
- **Struct lists hold both a decode and an encode form.**
  `tftp_option_list` has `raw`/`raw_len` (decode: the validated wire bytes,
  walked by the iterator) and `items`/`count` (encode: a caller array).
  Encode uses `items` if it is non-NULL, otherwise it copies `raw`, so
  decode followed by encode reproduces the original bytes. The alternatives
  considered were an encode builder API and separate decode/encode structs.
- **API per message:** `_decode(out, buf, len)`, `_encode(in, buf, cap,
  &written)` and `_encoded_size(in)`. The statuses are `OK`, `INVALID`
  and `NOSPACE` (encode only). Encode returns `INVALID` for input it cannot
  encode (unknown tag without a `_` arm, a value too wide for its field,
  NUL in a `cstr`, a message over its declared `max`, hand-filled `raw`
  list bytes that decode would reject), so encode never emits bytes that
  decode rejects. `_encoded_size` is exact when encode succeeds; for input
  encode rejects its result is meaningless. `*written` is set only on `OK`.
  Datagram protocols have no `INCOMPLETE`; a stream protocol would add one
  that reports how many bytes are still needed. The header also defines
  `<PROTO>_<MSG>_MIN_SIZE` and, where known, `_MAX_SIZE`.
- **Generated code layout:** two bounds-checked cursors (read and write)
  with primitive helpers (`rd_u16`, `rd_cstr`, `wr_u16`, ...), then one
  static `_read`/`_write`/`_size` triple per schema struct, each calling
  the helpers or other structs' triples field by field. A switch gets its
  own triple, `<struct>_<field>_read` etc., holding the C `switch`. A
  message's public `_decode`/`_encode`/`_encoded_size` wrap its triple.
  Writers for structs without views live in the core header; a struct
  holding a view has `_begin`/`_end` there for each such field, and its
  `_write` in `_gen.c` calls them (see "BPF encoding" in the roadmap).
  Reads and writes are one statement per field, `<P>_CHECK(...)` and
  `<P>_TRY(...)`, so a bit group can take several statements. Only the
  message functions and list iterators are public. Only the primitives
  the generated code calls are emitted (found by scanning it), and only
  structs reachable from a message, so `-Wunused-function` stays quiet.
  The only library dependency is `<string.h>` (`memchr`, `memcpy`,
  `memset`), which C23 freestanding provides, and only the write
  primitives use it. A BPF build does without: there they are loops.
- **Decode reads offsets, then makes pointers.** Decode lives in
  `<proto>_core.h`, all `static inline`: the read cursor (a buffer, an
  offset and an end, checked as `end - off < n`), the read primitives,
  one `_read` per struct, and a `<message>_core_decode` entry point per
  message. A struct holding a view, directly or nested, gets a
  `<struct>_core` twin whose views are `<proto>_span` offsets and
  lengths; structs without views are read into the public struct
  directly. List loops stop after the remaining length divided by the
  element's minimum size, so every loop has a bound. `_gen.c` includes
  the core header and adds the friendly layer: `<struct>_view` turns
  offsets into pointers for the public `_decode` and the iterators, and
  all of encode. The core header also holds the write cursor, an index
  cursor like the read cursor, and the write primitives, which the
  encoder in `_gen.c` uses. The primitives copy the buffer and offset
  into locals before writing: a byte store could alias the cursor, and
  clang then reloaded it after every byte, encoding 40% slower. Inlined, the layering costs nothing measurable. The core
  header is an implementation detail of `_gen.c`, outside the stable API
  that 1.0 will promise, even though BPF programs may include it (see
  the roadmap).
  Built with `__bpf__` defined, its functions are forced inline, every
  read is masked to `<P>_CAP` (a power of two, default 2048, that the
  program may define), longer messages are rejected, and so are lists of
  more than `<P>_LIST_MAX` elements (default 32).
- **Encoding a variable-length payload copies it** into the output buffer.
  Scatter-gather output (header bytes plus pointers for `writev`) is a
  possible later addition; writing nested values in place is planned
  (see "BPF encoding" in the roadmap).

## Validation

- **The codec enforces structure only.** That means everything needed for
  views to be safe and framing to be correct: lengths and counts in bounds,
  the NUL present, known union tags, constants matching, and the message
  consuming the whole datagram (trailing bytes are `INVALID`; a protocol
  that tolerates them would end with a `u8[..]` field). On encode it means,
  for example, no embedded NUL in a `cstr`. A successful decode guarantees
  the struct is safe to read ("parse, don't validate").
- **Lenient by default, where the RFCs ask for it:**
  - Reserved fields (`_`) and padding are ignored on decode and written as
    zero on encode (PCP requires this). So for a schema with either,
    decode then encode reproduces the input except in those bytes.
  - Union tags are closed: an unknown tag is `INVALID`, unless the switch
    has a `_ => u8[..]` fallback arm, which generates `body.unknown` as a
    byte view. PCP needs the fallback to answer an unsupported opcode with
    `UNSUPP_OPCODE`.
  - Enums that do not select a union branch are open: unknown values are
    stored as-is.
- **Semantic checks are not the codec's job.** Examples are TFTP's mode
  strings, block size ranges, expected block numbers, and PCP's
  mandatory-to-process option codes (0–127). Many depend on session state.
  They belong in the protocol state machine, written by hand.
- No constraint language for now. If the same kind of check keeps recurring
  across protocols, consider a small annotation such as `in 8..65464` that
  generates a separate, optional `_check()` function.

## Compiler pipeline

```
schema text --parse--> AST --check--> IR --emit--> _gen.h + _core.h + _gen.c
```

Written in Python (3.10 or later) with Lark, both build-time dependencies
only: the generated C depends on nothing.

**Distribution: one file, `pktc.pyz`.** `make` bundles the compiler's
modules and Lark (pure Python, MIT, with its license file) into a zipapp,
a zip file with a `#!/usr/bin/env python3` line. It runs as `./pktc.pyz
SCHEMA` wherever Python is installed, with nothing else (132 KB, about
0.25 s per schema); building it needs Lark. The alternatives were a pip package (the usual Python
route, but not a single file, and it needs pip) and a native executable
with the interpreter inside (PyInstaller, Nuitka: no Python needed, but
10-15 MB and one build per OS and architecture). Anyone compiling the
generated C almost certainly has Python, so the zipapp is enough for now;
a native build can be added on top if that changes.

Users download `pktc.pyz` from a GitHub release, or run `make install`
(`~/.local/bin/pktc`, or `PREFIX=...`). Pushing a tag `vX.Y.Z` runs
`.github/workflows/release.yml`, which checks the tag matches `pktc
--version` (`__version__` in `pktc.py`), builds the pyz and attaches it to
the release. `requirements.txt` pins Lark, so a release bundles a known
version. pip/pipx installs are not offered: the modules are top-level
(`schema`, `check`, `ir`, `emit`) and would collide with other packages in
site-packages; they would have to move into a `pktc/` package first.

1. **Parse:** `schema.py`, a Lark grammar plus a transformer into
   dataclasses. `python3 schema.py FILE` prints the AST. Syntax errors are
   reported as `file:line:column: unexpected '}'`, like the checker's
   errors. Lark's standalone generator (a parser module that needs no
   Lark) was tried and dropped: its output is MPL-2.0, while pktc is MIT
   and Lark itself is MIT, and its output is not reproducible (tables are
   numbered differently from run to run). Bundling Lark in the zipapp
   gives the same single file.
2. **Check:** `check.py`, `python3 check.py FILE`. It collects every
   error with its line number instead of stopping at the first. After it
   passes, later stages may assume a well-formed schema. Tests:
   `python3 -m unittest discover tests`.
   - Declarations: a `protocol` and at least one `message`; names unique
     and not built-in; `endian little` is rejected (not supported).
   - Enums: base is u1..u32; variant names and values unique; values fit
     the base.
   - Bit groups: consecutive integer fields end on a byte boundary within
     32 bits.
   - Constant fields are unsigned integers and the value fits; reserved
     fields are unsigned integers or fixed integer arrays; a struct must
     keep at least one C member.
   - `max` only on messages, not below the computed minimum and not at or
     above a computed maximum. `size_bounds()` computes both, and the IR
     reuses it for the size constants.
   - Types: every name resolves; a `message` is never used as a type;
     no struct contains itself, directly or indirectly; empty structs are
     rejected for now.
   - Arrays: elements are u8/u16/u32, or a struct only in a list (`S[..]`
     or `S[n]`), and that struct must not itself run to the end of the
     message.
   - Length fields: `d: u8[n]` and `d: S[n]` need `n` to be an earlier,
     non-constant unsigned field of the same struct, of any width, and `n`
     may size only one array. Integer arrays sized by a field must be
     `u8`, and only those can be padded (`pad n`, n ≥ 1).
   - Anything that runs to the end of the message must be last: a `[..]`
     field, a field of a struct that ends that way, or a switch with such
     an arm (including `_`).
   - Switches: the tag is an earlier field of enum type; arm tags are
     variants of it and appear once; arm types are structs; `_` stands
     alone, is the last arm and has type `u8[..]`.
   - C names: field names are not C keywords; distinct schema names stay
     distinct after snake_casing, and don't take names the generated code
     uses itself (`<proto>_status`, `_cstr`, `_bytes`, `_rd`, `_wr`,
     `<S>_list`, `<S>_iter`, `<struct>_<switch>`, `body.unknown`, and
     constants such as `<PROTO>_OK`, `_CHECK` and `<MSG>_MAX_SIZE`).
3. **Lower to an IR:** `ir.py`. A flat list of wire operations per
   struct (`Group` of `Bits`, `Cstr`, `Rest`, `Bytes`, `Fixed`, `Sub`,
   `List`, `Dispatch`), with every name already in C form, and
   structs ordered dependencies first. Decode, encode and size are all
   generated from the same list, so they cannot disagree. Fixed offsets
   are not computed; the constant parts of a size are folded
   (`2 + in->data.len`).
4. **Emit:** `emit.py`. Python f-strings for code that depends on
   the schema, and `string.Template` (`${p}` = prefix) for fixed C such as
   the primitives and list functions. Signatures that depend on name
   lengths are wrapped by one helper, so all output stays within 79
   columns. Long schema comments wrap one field per line.

`python3 pktc.py SCHEMA [-I DIR]... [-o OUTDIR] [--name NAME] [--fuzz]` runs all four
stages and writes `<proto>_gen.h`, `<proto>_core.h` and `<proto>_gen.c`
(next to the schema by default). `--fuzz` also writes `<proto>_fuzz.c`, a libFuzzer harness
(see "Testing").

**`--name NAME` renames the files, not the code:** it writes `NAME.h`,
`NAME_core.h`, `NAME.c` and `NAME_fuzz.c`, and the generated `#include`s follow. The C
prefix still comes from `protocol`, and so does the include guard
(`<PROTO>_GEN_H`), which stays unique per protocol whatever the file is
called. File and C names are separate because a project embedding the
code may have its own file layout, such as generated code in `wire.h`
and `wire.c` with C names that still start with `pcp_`. Spelling the file
name through `protocol` would have dragged the prefix along. `NAME` is a
bare file name; `-o` picks the directory.

## Testing

- **Golden files:** the generated code and fuzz harness in each
  `examples/<proto>` are committed; `tests/test_emit.py`
  regenerates them and fails if they differ. After changing the emitter,
  regenerate with `python3 pktc.py examples/<proto>/<proto>.pkt --fuzz`
  and review the diff.
- **Example tests:** `test_tftp.c`, `test_pcp.c` (packets laid out from
  RFC 6887), `test_ntp.c` (RFC 5905 and 9327) and `test_stun.c` (the RFC
  5769 test vectors, including their fingerprints and XOR-mapped
  addresses) are compiled with `-Werror` and sanitizers and run by
  `tests/test_emit.py`.
- **Generality:** `tests/test_emit.py` also generates two made-up
  protocols and round-trips packets through them: `demo` (u8/u32, u32
  enums, nested structs, switches in non-message structs, shared arms,
  several messages) and `bits` (a constant, enum, length and flags in one
  16-bit group, `u24`, signed `i8` and `i12`, `u16[3]`, reserved arrays,
  `pad 8` mid-message, a computed `MAX_SIZE`).
- **Round trip:** decode then encode gives back the same bytes, except for
  reserved fields and padding, which come back as zeros. Inside a decoded
  list nothing changes, because encode copies the list's raw bytes.
- **Fuzzing (libFuzzer via clang):** the harness is generated
  (`pktc.py --fuzz`), so every schema gets one. Each input is used twice:
  - *As a packet:* decode it; touch every view, list element and union arm
    so ASan checks them; it must re-encode to its own length, and fail with
    `NOSPACE` one byte short. Messages with no reserved fields or padding
    outside lists must re-encode to identical bytes. Messages with them
    must decode again and then re-encode identically, since reserved bytes
    and padding come back as zeros. The weaker check misses bugs that keep
    a message self-consistent: a STUN decoder ignoring its length field
    passed 2 million runs while STUN was wrongly treated as inexact
    (padding in attributes), and failed at once with the exact check.
  - *As a recipe:* generated `build_<struct>` functions read choices from
    it (tags, list counts, view lengths, field values masked to their
    widths) and build a valid message. It must encode to exactly
    `encoded_size` bytes (or be `INVALID` only when over its `MAX_SIZE`,
    declared or computed: a recipe can overflow an `S[len]` length),
    decode, and re-encode identically. Decoding random bytes alone rarely
    gets past length fields and padding: in a test with a bug planted in
    PCP option padding, decode-only fuzzing missed it for minutes, while
    the recipe side found it in about 4,000 runs.

  `tests/test_emit.py` generates and runs the harness for each example,
  `demo` and `bits` for 3 seconds each when clang is available.
  `PKTC_FUZZ_SECONDS=0` only builds the harnesses, and `PKTC_FUZZ_CC=`
  (empty) skips them; `CC` picks the compiler for the C tests. For
  longer runs, build the committed `examples/<proto>/<proto>_fuzz.c` with
  the command in its header comment.

- **CI** (`.github/workflows/ci.yml`) runs `make test` and `make check`
  on every push and pull request: Python 3.10 and the latest, GCC 14,
  Clang 20, and Homebrew LLVM on macOS. GCC 13 was dropped: it compiles
  the generated code, but only as `-std=c2x` (C23's draft name), and
  supporting that meant a knob in the Makefile, tests and CI for a
  compiler three releases old. It builds the fuzz harnesses
  but never runs them (`PKTC_FUZZ_SECONDS=0`): fuzzing is too CPU-hungry
  for CI, so it stays a local `make fuzz`.

## Status

Version 0.1.0. The pipeline is complete, and four protocols compile from
their schemas into tested, fuzzed C: TFTP, PCP, NTP and STUN. A fifth
schema, RFC 5780's attributes, extends STUN's.

The protocols came in that order, and each shaped the language:
- **TFTP:** the first target. Its C was written by hand, then the emitter
  was built to reproduce it.
- **PCP:** bitfields, constant and reserved fields, fixed arrays, length
  fields, padding, the `_` fallback arm, `const`, `max`, and the size
  constants.
- **NTP and STUN:** signed integers, `S[len]`, and field padding (which
  replaced `pad(n)`). Neither needed an escape hatch.
- **STUN's RFC 5780 attributes:** `extend`, and the wrapping of long
  names, which its `stun_nat_` prefix was the first to need.

## Roadmap

**Toward 1.0.** 1.0 will promise stability for the schema language, the
generated C API (names, signatures, statuses, constants) and the command
line; the formatting of generated code and its internal helpers are not
covered. Until then, 0.x releases may break any of them. Tag 1.0 when:
- CI has settled which compilers are supported;
- a protocol outside the design set works without breaking changes:
  - DNS: element counts, name compression, and so the first real escape
    hatch;
  - or DHCP: options that end at an END code, inside a fixed-size BOOTP
    header;
- someone other than the author has written a schema with it.

**BPF decoding.** A STUN server answering Binding requests from XDP
needs a decoder that the kernel's verifier accepts. The original output
failed there for three reasons: the public functions are global, so the
verifier checks each on its own and rejects the buffer pointers they
take; it called `memcpy`, `memset` and `memchr`; and its `end - p` bounds
checks proved nothing to the verifier. The grammar itself needs no
restriction: the checker already rejects recursive structs, and every
construct is a bounded read. Decode is therefore split in two layers
(see "Generated C"):
- *The core layer*, `<proto>_core.h`, decodes from a buffer and a length
  into views that are offsets and lengths, with an index cursor, bounded
  list loops and no libc. A BPF program includes it directly. Macros are
  the only difference between the builds:

  | Macro | BPF | Native |
  |---|---|---|
  | Offset mask `<P>_AT` | `off & (<P>_CAP - 1)` | `off` |
  | Inlining `<P>_INLINE` | `always_inline` | `static inline` |
  | List loop `<P>_REPEAT` | at most `<P>_LIST_MAX` times | unbounded |

  A BPF program decodes from a copy of the packet in a map buffer of
  `<P>_CAP` bytes, not from the packet itself: a masked offset into a map
  value is always in bounds, whereas reading the packet at variable
  offsets depends on verifier rules that differ between kernels. The
  copy also covers multi-buffer frames. Messages longer than `<P>_CAP`
  are rejected and left to userspace, as are lists of more than
  `<P>_LIST_MAX` elements (default 32). The verifier walks a loop one
  iteration at a time and the read offset differs in each, so a loop
  bounded only by the message length exhausts its budget, with plain
  `for` loops and with `bpf_repeat` alike; a small constant cap keeps it
  to a few hundred instructions. The cap only holds if the count survives
  optimization: every element takes at least its minimum size, so the
  compiler can prove the loop reaches the end of the list first and drop
  the count, which clang 20 does for STUN's attribute list. An empty
  `asm` in the loop condition, as in libbpf's `barrier_var()`, hides the
  count from the compiler and keeps it.
- *The friendly layer*, `_gen.c`, is the public API: `_decode` with
  pointer views and the list iterators, calling the core and turning
  offsets into pointers, plus all of encode. BPF encoding is planned
  below.

Steps:
1. Done: core plus friendly decode. Decode is as fast as before with gcc
   and clang.
2. Done: the core header, always generated, with the BPF macros. Tests
   build every example's core decoders with `clang --target=bpf` and
   check the object calls nothing outside itself and exports only the
   caller's functions.
3. Done: the STUN decoder, loaded in an XDP program on kernel 7.3,
   verifies at 160 instructions and decodes the RFC 5769 request. Loading
   needs root, so this check stays with the XDP program rather than in
   pktc's tests. Decoded structs that do not fit the 512-byte stack would
   go in a per-CPU map; STUN's fit.
4. Fuzz the core built with the BPF macros on the host against the
   friendly decoder: every input must decode the same way, or be longer
   than `<P>_CAP`, or hold a list longer than `<P>_LIST_MAX`.
5. A core iterator for lists, so a BPF program need not walk them with
   the cursor and `_read` by hand.

**BPF encoding.** The same STUN server builds its answer in XDP, and
should not hand-write the layout pktc already knows. The buffer an
encoder is given is the one that gets sent, so nothing is encoded
anywhere else first and copied in. The current encoder cannot do that
for nested values: a STUN answer's XOR-MAPPED-ADDRESS value is an
encoded Address, which the caller encodes into a buffer of its own and
points the attribute's `value` at. A BPF program cannot follow such a
pointer, and the copy is what the rule above excludes. Encoding is
therefore written from the outside in, through the caller's cursor:

- *Fields holding a view* are the ones `in` cannot hold by value:
  `u8[len]`, `u8[..]`, `cstr`, lists, and structs or switches that
  contain one, the same fields that give decode its `_core` twins. The
  rest, fixed-size fields, fixed structs and switches whose arms are all
  fixed, are written from `in` (STUN's Address has no view at all).
- *A struct with no view* gets `<struct>_write(w, in)`, which writes it
  whole.
- *Every field holding a view* gets `<struct>_<field>_begin(w, in,
  &mark)` and `<struct>_<field>_end(w, in, &mark)`. Begin writes the
  other fields since the previous such field, with this one's length
  field as zero, and records in `mark` where the contents start and
  where the length goes. The caller then writes the contents with the
  same cursor: nested `_write`s or `_begin`/`_end` pairs, list elements,
  or bytes with `<p>_wr_raw`. End measures them, fills in the length (or
  returns `INVALID` if it does not fit), writes the padding or a
  `cstr`'s NUL (`INVALID` if the contents hold one), and, after the
  last such field, the fields that follow it. Ends with nothing to do
  are generated anyway, so the caller's code does not depend on the
  kind of field.
- *A length field is filled in by end, so nothing of variable size may
  come between it and its array.* The checker rejects that (`n: u8; s:
  cstr; d: u8[n];`): end would not know where the length went. No
  example needs it.
- *Arguments.* `in` is the public struct; begin and end read only the
  members that are not views. `struct <p>_mark { size_t start; size_t
  length_at; }` is the caller's: `start` is also where the caller finds
  the contents afterwards, for instance to fill in a checksum.
- *Order is the caller's job.* Calls must follow the schema's field
  order, with the chosen switch arm matching its tag. Nothing checks
  this at run time: a mistake writes wrong bytes, never out of bounds,
  because every write goes through the bounded cursor.
- *The cursor* is an index cursor in `_core.h`,
  `struct <p>_wr { uint8_t *buf; size_t off; size_t end; }`, masked with
  `<P>_AT` under `__bpf__` like the read cursor, with loops in place of
  `memcpy`, `memset` and `memchr`. Native builds keep the library calls:
  gcc does not turn the copy loop into `memcpy`, because the source may
  overlap the buffer, and encoded 25% slower with it. Under `__bpf__`
  the buffer must hold `<P>_CAP` bytes.
- *Filling in a length* stores it when it fills its bit group, and ORs
  it in when it shares the group with other fields. gcc encoded STUN a
  quarter slower when every length was ORed in.
- *The public encoder* is built on top: `<msg>_encode` writes each
  field holding a view from its pointers between its begin and end, so
  its API and output do not change. It still checks each length before
  writing anything, so a length that cannot fit is `INVALID` whatever
  the buffer's size; a NUL in a `cstr` is now found by end, so with too
  small a buffer it can be `NOSPACE` instead. Views must not overlap
  the output buffer, as `memcpy` requires. `_encoded_size` stays as it
  is.

For the STUN answer, with `TRY` returning on any status but `OK`:

```c
struct stun_wire_wr w = { buf, 0, STUN_WIRE_CAP };
struct stun_wire_mark attributes, value;
struct stun_wire_message m = { .type = STUN_WIRE_TYPE_BINDING_SUCCESS };
memcpy(m.transaction_id, request.transaction_id, 12);
TRY(stun_wire_message_attributes_begin(&w, &m, &attributes));

struct stun_wire_attribute a = {
    .type = STUN_WIRE_ATTRIBUTE_TYPE_XOR_MAPPED_ADDRESS,
};
TRY(stun_wire_attribute_value_begin(&w, &a, &value));
TRY(stun_wire_address_write(&w, &xored));
TRY(stun_wire_attribute_value_end(&w, &a, &value));

a.type = STUN_WIRE_ATTRIBUTE_TYPE_FINGERPRINT;
TRY(stun_wire_attribute_value_begin(&w, &a, &value));
TRY(stun_wire_fingerprint_write(&w, &(struct stun_wire_fingerprint){ 0 }));
TRY(stun_wire_attribute_value_end(&w, &a, &value));
TRY(stun_wire_message_attributes_end(&w, &m, &attributes));
/* the CRC covers the message up to FINGERPRINT, length included */
```

The caller then writes the CRC at `value.start` with a cursor over
those four bytes. The XOR with the cookie and the CRC are STUN's rules,
not layout, and stay with the caller.

Steps:
1. Done: the index write cursor in `_core.h`, with the public encoder
   on it. Encoding STUN's RFC 5769 request takes as long as before with
   gcc and a fifth less with clang.
2. Done: `_write` for structs with no view, and `_begin`/`_end` for
   fields holding one, in `_core.h`, with the public encoder rebuilt on
   them. The STUN example writes a response in place and compares it
   with the public encoder's, and the BPF build check calls every
   writer. Encoding the RFC 5769 request takes 5% longer than before
   with gcc and a fifth less with clang.
3. The STUN server's XDP program builds its answer with them.

**Extending a schema.** Many protocols define a base and let later RFCs
add to it: STUN's attribute types and methods, DHCP options, DNS record
types, BGP path attributes, TLS extensions, PCP opcodes. The base fixes
a framing (usually a type, a length and a value) and a registry of
types; an extension adds registry entries and the layout of each one's
value. A STUN server doing NAT behavior discovery (RFC 5780) is the
first case: it adds CHANGE-REQUEST, RESPONSE-PORT, PADDING,
RESPONSE-ORIGIN and OTHER-ADDRESS to STUN without changing the library
that decodes STUN.

- *Layered, not merged.* pktc generates only the extension. The base's
  generated code is used as its project ships it and is never
  regenerated, so a program links one copy of it and several extensions
  can sit on one base independently. The base decoder still sees an
  added value as one it does not know, with its bytes: STUN's attribute
  value is a `u8[length]` view, and a base `switch` passes unknown arms
  to its `_ => u8[..]` fallback. The extension decodes those bytes with
  its own decoders. A base whose `switch` has no fallback cannot be
  extended there, which is the base's choice to make.
- *Syntax.* The schema names its base first, then adds to it:

  ```
  protocol stund_wire;
  extend "stun.pkt";

  extend enum AttributeType {
    CHANGE_REQUEST = 0x0003,
    PADDING = 0x0026,
    RESPONSE_PORT = 0x0027,
    RESPONSE_ORIGIN = 0x802B,
    OTHER_ADDRESS = 0x802C,
  }

  message ChangeRequest {
    _: u29 = 0;
    change_ip: u1;
    change_port: u1;
    _: u1 = 0;
  }
  ```

  `extend "file"` is looked up next to the schema, then in each `-I`
  directory, as a quoted C include is, so a build can point at the base
  project's source. The base's
  types, enums and constants are in scope by name (`Address` needs no
  copy); `endian` comes from the base and cannot be restated. One base
  per schema; an extension of an extension waits for a use.
- *Checking.* The checker parses and checks the base as usual, then the
  extension against it: an added enum value or name must not already be
  in the enum, and the extension cannot redefine a base name. An
  extension that adds no values is plain reuse of the base's types, so
  no separate `import` is needed until a schema wants types without
  being an extension.
- *Generated C.* The extension's files include the base's `_gen.h` and
  `_core.h` and use the base's status, views, cursors, spans, marks,
  `CAP` and `LIST_MAX`, and the base's structs and core functions for
  base types. So an extension writer takes the base's
  `struct stun_wire_wr`, and the XDP answer writes RESPONSE-ORIGIN into
  the attribute that `stun_wire_attribute_value_begin` opened. Its code
  is generated as any schema's is, then the names of the runtime (status,
  cursors, views, macros) and of every primitive the base's `_core.h`
  has are changed to the base's before the code is laid out, so the
  extension's signatures say what they take. pktc knows what the base
  has because it generates the base's core header again, in memory, from
  the base schema. What the base lacks, such as spans when no base struct
  holds a view, or a primitive the base never calls, the extension
  defines under its own prefix, on the base's types. Its own names carry
  its own prefix (`stund_wire_change_request_read`). An added enum value is a constant
  of the base's enum type under that prefix
  (`constexpr enum stun_wire_attribute_type
  STUND_WIRE_ATTRIBUTE_TYPE_CHANGE_REQUEST`), since C cannot add to an
  enum, so it can be stored in the base's fields without a cast; a
  switch over such an enum switches on its integer value, because the
  added values are not the enum's enumerators.
- *Base structs.* The base's size functions, views and list helpers are
  static in its `_gen.c`, so an extension can use a base struct only if
  its core reader and writer are all it needs: the base must generate
  it (a base message reaches it), it must have a fixed size and no
  views, and it cannot be a list element. The checker says so. Base
  messages are used as themselves, not as fields: RESPONSE-ORIGIN's
  value is an `Address`, decoded with the base's own function.
- *Keeping the two in step.* The base schema and the base's generated
  headers must come from the same version of the base. A build gets
  both from one checkout, which is what the `-I` lookup encourages.
  Every `_core.h` defines `<P>_SCHEMA_HASH`, 64 bits of SHA-256 over the
  header's own text, without that line and the generated files' names.
  An extension's `_core.h` has a `static_assert` that the base's hash is
  the one pktc computed for the base's header when generating the
  extension. So it fails to compile if that header came from another
  version of the base schema or from a pktc that generates it
  differently, and nothing else trips it: not a comment in the base
  schema, a pktc release that leaves the header alone, or `--name`. A
  version number could not do this, since the core header is internal
  and may change in any release; nor could a commit ID, which an
  installed `pktc.pyz` lacks and which misses uncommitted changes.
- *Fuzzing.* `--fuzz` writes a harness for the extension's own
  messages, with the same packet and recipe checks. The base's recipe
  builders are static in the base's harness, so the extension's harness
  generates its own for the base types it uses, such as `Address`. The
  two layers are not fuzzed together: pktc does not know which added
  value goes with which message, so it cannot build a STUN message whose
  attributes hold extension values. Declaring that binding (for example
  `extend Attribute.value by type { CHANGE_REQUEST => ChangeRequest }`)
  would let the harness do it and pktc generate the dispatch, but needs
  the base to type `Attribute.type` as `AttributeType`; it waits for a
  base with enough extension values to want it, such as TURN's.

Steps:
1. Done: `extend "file"`, `-I`, base names in scope, `extend enum`, and
   the checker rules, with tests. Errors in the base name its file. Until
   step 2, compiling an extension stops after checking it.
2. Done: generated extension files on the base's headers, and the schema
   hash. Tests build an extension natively with gcc and clang, for BPF
   with no calls, and fuzzed; write an extension value into a base
   attribute with both writers on one cursor; and check that a changed
   base fails to compile.
3. Done: `examples/stun_nat`, RFC 5780's attributes on `examples/stun`,
   with C tests that build a request with both codecs' writers on one
   cursor and write RESPONSE-ORIGIN with STUN's `Address`; golden, width,
   BPF and fuzz tests; and `make check` and `make fuzz`, which build an
   example against its base's code.
4. The STUN server's RFC 5780 schema on libstun's `stun.pkt`.

**Smaller items:**
- `INVALID` does not say which field failed, which makes bad packets
  hard to debug.
- The fuzz harness can report a false failure when an `S[len]` length
  overflows while the message stays under its `MAX_SIZE`. This cannot
  happen in the examples.
- Possible additions, each only if someone needs it:
  - scatter-gather encoding;
  - `INCOMPLETE` for stream protocols (see "Generated C");
  - a pip package, which first needs the modules moved into a `pktc/`
    package;
  - a native executable built with PyInstaller.
