"""Generator tests. Run with: python3 -m unittest discover tests"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from check import check  # noqa: E402
from emit import Emitter, emit, emit_fuzz  # noqa: E402
from ir import lower  # noqa: E402
import pktc  # noqa: E402
from pktc import compile_schema  # noqa: E402
from schema import parse  # noqa: E402

CFLAGS = ["-std=c23", "-Wall", "-Wextra", "-pedantic", "-Werror"]
SANITIZE = ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
# Environment knobs, for CI:
#   CC                  C compiler for the example and generated-code tests
#   PKTC_FUZZ_CC        clang for the libFuzzer harnesses ("" skips them)
#   PKTC_FUZZ_SECONDS   how long to run each harness (0: only build it)
CC = os.environ.get("CC") or "gcc"
FUZZ_CC = os.environ.get("PKTC_FUZZ_CC", "clang")
FUZZ_SECONDS = int(os.environ.get("PKTC_FUZZ_SECONDS", "3"))
HAVE_CC = shutil.which(CC) is not None
HAVE_FUZZ_CC = bool(FUZZ_CC) and shutil.which(FUZZ_CC) is not None
HAVE_MAKE = shutil.which("make") is not None
EXAMPLES = ["tftp", "pcp", "ntp", "stun"]

# Covers what TFTP does not: u8/u32 fields, a u32 enum, an enum field that is
# not a switch tag, a nested struct, a switch in a non-message struct that
# covers only some variants, two arms of the same type, two messages, and an
# unused struct (which must not be emitted).
DEMO = """
protocol demo;

enum Kind : u8 { PING = 1, PONG = 2, INFO = 3, NOTE = 4 }
enum Color : u32 { RED = 0x10000, BLUE = 2 }

message Frame {
    version: u8;
    kind: Kind;
    stamp: u32;
    color: Color;
    hdr: Header;
    body: switch (kind) {
        PING, PONG => Echo,
        INFO       => Info,
        NOTE       => Echo,
    };
}

message Hello { name: cstr; items: Item[..]; }

struct Header { id: u16; flags: u8; }
struct Echo   { seq: u32; payload: u8[..]; }
struct Info   { k: Kind; inner: Inner; }
struct Inner  { tag: Kind; v: switch (tag) { PING => Header, }; }
struct Item   { key: u8; text: cstr; }
struct Unused { x: u8; }
"""

DEMO_TEST = r"""
#include <stdio.h>
#include <string.h>
#include "demo_gen.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void round_trip_frame(const uint8_t *buf, size_t len, struct demo_frame *f) {
    CHECK(demo_frame_decode(f, buf, len) == DEMO_OK);
    CHECK(demo_frame_encoded_size(f) == len);
    uint8_t out[64];
    size_t n = 0;
    CHECK(demo_frame_encode(f, out, sizeof out, &n) == DEMO_OK);
    CHECK(n == len && memcmp(out, buf, len) == 0);
    CHECK(demo_frame_encode(f, out, len - 1, &n) == DEMO_NOSPACE);
}

int main(void) {
    struct demo_frame f;

    /* NOTE: a second arm sharing the Echo member. */
    static const uint8_t note[] = {
        7, 4, 0x01, 0x02, 0x03, 0x04, 0x00, 0x01, 0x00, 0x00,  /* version kind stamp color */
        0xab, 0xcd, 0x05,                                      /* hdr */
        0x00, 0x00, 0x00, 0x09, 'h', 'i',                      /* Echo */
    };
    round_trip_frame(note, sizeof note, &f);
    CHECK(f.version == 7 && f.kind == DEMO_KIND_NOTE);
    CHECK(f.stamp == 0x01020304 && f.color == DEMO_COLOR_RED);
    CHECK(f.hdr.id == 0xabcd && f.hdr.flags == 5);
    CHECK(f.body.echo.seq == 9 && f.body.echo.payload.len == 2);

    /* INFO: nested struct with its own switch. */
    static const uint8_t info[] = {
        1, 3, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0,  /* header fields, color BLUE */
        4,                                      /* Info.k = NOTE (open enum) */
        1, 0x12, 0x34, 0x56,                    /* Inner: tag PING -> Header */
    };
    round_trip_frame(info, sizeof info, &f);
    CHECK(f.color == DEMO_COLOR_BLUE && f.body.info.k == DEMO_KIND_NOTE);
    CHECK(f.body.info.inner.tag == DEMO_KIND_PING);
    CHECK(f.body.info.inner.v.header.id == 0x1234);

    /* Inner's switch only covers PING. */
    static const uint8_t bad_inner[] = { 1, 3, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 4, 2, 0, 0, 0 };
    CHECK(demo_frame_decode(&f, bad_inner, sizeof bad_inner) == DEMO_INVALID);

    /* Second message, with a list. */
    static const uint8_t hello[] = { 'x', 0, 1, 'a', 0, 2, 'b', 'c', 0 };
    struct demo_hello h;
    CHECK(demo_hello_decode(&h, hello, sizeof hello) == DEMO_OK);
    struct demo_item_iter it;
    struct demo_item item;
    demo_item_iter_init(&it, &h.items);
    CHECK(demo_item_iter_next(&it, &item) && item.key == 1 && strcmp(item.text.ptr, "a") == 0);
    CHECK(demo_item_iter_next(&it, &item) && item.key == 2 && strcmp(item.text.ptr, "bc") == 0);
    CHECK(!demo_item_iter_next(&it, &item));

    static const struct demo_item items[] = { { 1, DEMO_CSTR("a") }, { 2, DEMO_CSTR("bc") } };
    struct demo_hello h2 = { .name = DEMO_CSTR("x"), .items = { .items = items, .count = 2 } };
    uint8_t out[32];
    size_t n = 0;
    CHECK(demo_hello_encode(&h2, out, sizeof out, &n) == DEMO_OK);
    CHECK(n == sizeof hello && memcmp(out, hello, n) == 0);

    if (fails)
        return 1;
    puts("ok");
    return 0;
}
"""


# Covers what PCP does not: a 16-bit group holding a constant, a 3-bit enum,
# a 6-bit length and 3-bit flags (all at different shifts), a u24 member,
# signed fields (a whole i8, and an i12 with bits below it), a u16 array, a
# reserved array, padding mid-message, and a computed MAX_SIZE.
BITS = """
protocol bits;

enum Mode : u3 { OFF = 0, ON = 5 }

message Rec {
    ver: u4 = 9;
    mode: Mode;
    n: u6;
    flags: u3;
    id: u24;
    temp: i8;
    off: i12;
    k: u4;
    words: u16[3];
    _: u8[2];
    data: u8[n] pad 8;
    last: u32;
}
"""

BITS_TEST = r"""
#include <stdio.h>
#include <string.h>
#include "bits_gen.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static_assert(BITS_REC_MIN_SIZE == 20);  /* 16 + no data + 4 */
static_assert(BITS_REC_MAX_SIZE == 84);  /* 16 + 63 padded to 64 + 4 */

int main(void) {
    /* 9 << 12 | ON << 9 | 5 << 3 | 6 == 0x9a2e */
    static const uint8_t rec[] = {
        0x9a, 0x2e, 0x12, 0x34, 0x56,
        0xfd, 0xff, 0xe5,  /* temp -3, off -2, k 5 */
        0x01, 0x02, 0x03, 0x04, 0xff, 0xfe, 0, 0,
        'a', 'b', 'c', 'd', 'e', 0, 0, 0, 0xde, 0xad, 0xbe, 0xef,
    };
    struct bits_rec r;
    CHECK(bits_rec_decode(&r, rec, sizeof rec) == BITS_OK);
    CHECK(r.mode == BITS_MODE_ON && r.flags == 6 && r.id == 0x123456);
    CHECK(r.temp == -3 && r.off == -2 && r.k == 5);
    CHECK(r.words[0] == 0x0102 && r.words[2] == 0xfffe);
    CHECK(r.data.len == 5 && memcmp(r.data.ptr, "abcde", 5) == 0);
    CHECK(r.last == 0xdeadbeef);

    uint8_t out[128];
    size_t n = 0;
    CHECK(bits_rec_encoded_size(&r) == sizeof rec);
    CHECK(bits_rec_encode(&r, out, sizeof out, &n) == BITS_OK);
    CHECK(n == sizeof rec && memcmp(out, rec, n) == 0);
    for (size_t cap = 0; cap < sizeof rec; cap++)
        CHECK(bits_rec_encode(&r, out, cap, &n) == BITS_NOSPACE);

    uint8_t bad[sizeof rec];
    memcpy(bad, rec, sizeof bad);
    bad[0] = 0x8a;  /* ver 8, not 9 */
    CHECK(bits_rec_decode(&r, bad, sizeof bad) == BITS_INVALID);
    CHECK(bits_rec_decode(&r, rec, sizeof rec - 1) == BITS_INVALID);

    CHECK(bits_rec_decode(&r, rec, sizeof rec) == BITS_OK);
    r.flags = 8;  /* too wide for u3 */
    CHECK(bits_rec_encode(&r, out, sizeof out, &n) == BITS_INVALID);
    r.flags = 0;
    r.id = 0x1000000;  /* too wide for u24 */
    CHECK(bits_rec_encode(&r, out, sizeof out, &n) == BITS_INVALID);
    r.id = 0;
    r.off = 2048;  /* too wide for i12 */
    CHECK(bits_rec_encode(&r, out, sizeof out, &n) == BITS_INVALID);
    r.off = -2049;
    CHECK(bits_rec_encode(&r, out, sizeof out, &n) == BITS_INVALID);
    r.off = -2048;
    r.temp = -128;
    CHECK(bits_rec_encode(&r, out, sizeof out, &n) == BITS_OK);
    CHECK(out[5] == 0x80 && out[6] == 0x80 && out[7] == 0x05);
    struct bits_rec back;
    CHECK(bits_rec_decode(&back, out, n) == BITS_OK);
    CHECK(back.temp == -128 && back.off == -2048 && back.k == 5);
    static const uint8_t big[64] = { 0 };
    r.data = (struct bits_bytes){ big, sizeof big };  /* too long for the u6 length */
    CHECK(bits_rec_encode(&r, out, sizeof out, &n) == BITS_INVALID);

    if (fails)
        return 1;
    puts("ok");
    return 0;
}
"""


def generate(text: str, source: str = "test.pkt") -> tuple[str, str, str]:
    s = parse(text)
    check(s)
    return emit(lower(s, source))


def example_files(proto: str) -> dict[str, str]:
    """An example's generated files, as they are committed, and its base's,
    for an example that extends another."""
    d = ROOT / "examples" / proto
    files = {p.name: p.read_text() for p in d.iterdir() if p.suffix in (".h", ".c")}
    base = re.search(r'^extend "\.\./(\w+)/', (d / f"{proto}.pkt").read_text(), re.M)
    if base:
        b = ROOT / "examples" / base[1]
        files |= {p.name: p.read_text() for p in b.iterdir()
                  if p.name.startswith(f"{base[1]}_")}
    return files


def fuzz_source(text: str, source: str = "test.pkt") -> str:
    s = parse(text)
    check(s)
    return emit_fuzz(lower(s, source))


class Golden(unittest.TestCase):
    """The committed example code must be what the generator produces now."""
    def check_example(self, proto: str):
        d = ROOT / "examples" / proto
        name, files = compile_schema(d / f"{proto}.pkt", fuzz=True)
        self.assertEqual(name, proto)
        stale = f"is stale: run python3 pktc.py examples/{proto}/{proto}.pkt --fuzz"
        for fname, text in files.items():
            self.assertEqual(text, (d / fname).read_text(), f"{fname} {stale}")

    def test_tftp(self):
        self.check_example("tftp")

    def test_pcp(self):
        self.check_example("pcp")

    def test_ntp(self):
        self.check_example("ntp")

    def test_stun(self):
        self.check_example("stun")

    def test_stun_nat(self):
        self.check_example("stun_nat")


class Output(unittest.TestCase):
    def test_unused_struct_not_emitted(self):
        h, core, c = generate(DEMO)
        self.assertNotIn("unused", h + core + c)

    def test_shared_arm_member(self):
        h, _, _ = generate(DEMO)
        self.assertIn("struct demo_echo echo;  /* PING, PONG, NOTE */", h)

    def test_only_used_primitives(self):
        _, core, c = generate("protocol p; message M { a: u16; }")
        self.assertIn("p_rd_u16", core)
        self.assertIn("p_wr_u16", core)
        for absent in ("rd_u8", "rd_u32", "rd_cstr", "rd_rest", "wr_raw", "cstr_size",
                       "p_span", "p_mark", "_view"):
            self.assertNotIn(absent, core + c)
        # The source includes the core header and does not repeat its primitives.
        self.assertNotIn("p_rd_u16(struct", c)
        self.assertNotIn("p_wr_u16(struct", c)

    def test_constexpr_constants(self):
        h, _, _ = generate("protocol p; const PORT: u16 = 5351; const KEY: u32 = 0x2112A442;"
                        " message M max 9 { n: u8; d: u8[n]; }")
        self.assertIn("constexpr uint16_t P_PORT = 5351;", h)
        self.assertIn("constexpr uint32_t P_KEY  = 0x2112A442;", h)  # as written
        self.assertIn("constexpr size_t P_M_MAX_SIZE = 9;", h)
        h, _, _ = generate("protocol p; const A: u3 = 4; const LONG: u16 = 1; message M { a: u8; }")
        self.assertIn("constexpr uint8_t  P_A    = 4;\nconstexpr uint16_t P_LONG = 1;", h)

    def test_no_max_size_when_unbounded(self):
        h, _, _ = generate(DEMO)
        self.assertIn("DEMO_HELLO_MIN_SIZE", h)
        self.assertNotIn("DEMO_HELLO_MAX_SIZE", h)

    def test_lines_fit(self):
        examples = [(ROOT / "examples" / p / f"{p}.pkt").read_text() for p in EXAMPLES]
        for text in (DEMO, BITS, *examples):
            h, core, c = generate(text)
            f = fuzz_source(text)
            long = [l for l in (h + core + c + f).splitlines() if len(l) > 79]
            self.assertEqual(long, [])
        _, files = compile_schema(ROOT / "examples/stun_nat/stun_nat.pkt", fuzz=True)
        long = [l for text in files.values() for l in text.splitlines() if len(l) > 79]
        self.assertEqual(long, [])

    def test_comment_wraps_with_words(self):
        # fits but for its closing */: the last word moves down with it
        h, _, _ = generate("protocol p;\nmessage Abcdefghijklmnop { a: u8; }\n")
        self.assertIn("/* Exact number of bytes p_abcdefghijklmnop_encode will write, "
                      "if it\n * succeeds. */", h)

    def test_strict_round_trip_only_without_reserved(self):
        self.assertIn("give back the input exactly", fuzz_source(DEMO))
        self.assertIn("has reserved fields or padding", fuzz_source(BITS))

    def test_name_changes_file_names_only(self):
        # The header is unchanged and the source differs in its #include;
        # C names still come from the protocol.
        s = parse(DEMO)
        check(s)
        proto = lower(s, "demo.pkt")
        h, core, c = emit(proto)
        named_h, named_core, named_c = emit(proto, "codec")
        self.assertEqual(named_h, h)
        self.assertEqual(named_core, core.replace("under demo_gen.c", "under codec.c", 1)
                         .replace('#include "demo_gen.h"', '#include "codec.h"', 1))
        self.assertEqual(named_c, c.replace('#include "demo_core.h"',
                                            '#include "codec_core.h"', 1))
        f = emit_fuzz(proto, "codec")
        self.assertIn('#include "codec.h"', f)
        self.assertIn("codec_fuzz.c codec.c -o codec_fuzz", f)
        self.assertNotIn("demo_gen", f)

    def test_padding_in_lists_is_exact(self):
        # Decoded lists are re-encoded from their raw bytes, padding and all.
        self.assertIn("give back the input exactly", fuzz_source(
            "protocol p; message M { n: u8; s: S[n]; }"
            " struct S { _: u8; len: u8; v: u8[len] pad 4; }"))


class CommandLine(unittest.TestCase):
    def pktc(self, *args: str) -> subprocess.CompletedProcess:
        return subprocess.run([sys.executable, str(ROOT / "pktc.py"), *args],
                              capture_output=True, text=True)

    def test_name(self):
        with tempfile.TemporaryDirectory() as tmp:
            run = self.pktc(str(ROOT / "examples/stun/stun.pkt"), "-o", tmp,
                            "--name", "stun_codec", "--fuzz")
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(sorted(p.name for p in pathlib.Path(tmp).iterdir()),
                             ["stun_codec.c", "stun_codec.h", "stun_codec_core.h",
                              "stun_codec_fuzz.c"])

    def test_bad_name(self):
        schema = str(ROOT / "examples/stun/stun.pkt")
        for name, error in [("out/stun", "is not a file name"), ("..", "is not a file name"),
                            ("", "is not a file name"), ("stun.h", "has an extension")]:
            run = self.pktc(schema, "--name", name)
            self.assertEqual(run.returncode, 2, name)
            self.assertIn(error, run.stderr)

    def test_extend(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            (d / "base").mkdir()
            (d / "base/p.pkt").write_text("protocol p;\nmessage M { a: u8; }\n")
            (d / "q.pkt").write_text('protocol q;\nextend "p.pkt";\nmessage N { m: M; }\n')
            (d / "r.pkt").write_text('protocol r;\nextend "q.pkt";\n')
            run = self.pktc(str(d / "q.pkt"))
            self.assertEqual(run.returncode, 1)
            self.assertIn("q.pkt:2: cannot find base 'p.pkt'", run.stderr)
            run = self.pktc("-I", str(d / "base"), str(d / "q.pkt"))
            self.assertIn("q.pkt:3: N.m: M is a message", run.stderr)
            run = self.pktc("-I", str(d / "base"), str(d / "r.pkt"))
            self.assertIn("q.pkt:3: N.m: M is a message", run.stderr)
            (d / "q.pkt").write_text('protocol q;\nextend "p.pkt";\n')
            run = self.pktc("-I", str(d / "base"), str(d / "r.pkt"))
            self.assertIn("r.pkt:2: 'q.pkt' extends another schema", run.stderr)


@unittest.skipUnless(HAVE_MAKE, "make not found")
class Package(unittest.TestCase):
    """make builds pktc.pyz, which carries Lark inside and needs nothing
    outside the standard library (python3 -S skips site-packages)."""

    def test_pyz(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            pyz = d / "pktc.pyz"
            subprocess.run(["make", "-s", f"BUILD={d / 'build'}", f"PYZ={pyz}", str(pyz)],
                           cwd=ROOT, check=True, capture_output=True)
            run = subprocess.run([sys.executable, "-S", str(pyz),
                                  str(ROOT / "examples/stun/stun.pkt"), "-o", tmp, "--fuzz"],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            for name in ("stun_gen.h", "stun_core.h", "stun_gen.c", "stun_fuzz.c"):
                self.assertEqual((d / name).read_text(),
                                 (ROOT / "examples/stun" / name).read_text(), name)

            bad = d / "bad.pkt"
            bad.write_text("protocol p;\nmessage M { a: u8 }\n")
            run = subprocess.run([sys.executable, "-S", str(pyz), str(bad)],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, 1)
            self.assertEqual(run.stderr, f"{bad}:2:19: unexpected '}}'\n")

            run = subprocess.run([sys.executable, "-S", str(pyz), "--version"],
                                 capture_output=True, text=True)
            self.assertEqual(run.stdout, f"pktc {pktc.__version__}\n")


@unittest.skipUnless(HAVE_CC, f"{CC} not found")
class Compiles(unittest.TestCase):
    def build_and_run(self, files: dict[str, str], sources: list[str]) -> str:
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            for name, text in files.items():
                (d / name).write_text(text)
            exe = d / "a.out"
            build = subprocess.run([CC, *CFLAGS, *SANITIZE, *sources, "-o", str(exe)],
                                   cwd=d, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], cwd=d, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            return run.stdout

    def test_demo(self):
        h, core, c = generate(DEMO, "demo.pkt")
        out = self.build_and_run({"demo_gen.h": h, "demo_core.h": core, "demo_gen.c": c,
                                  "t.c": DEMO_TEST},
                                 ["t.c", "demo_gen.c"])
        self.assertEqual(out.strip(), "ok")

    def test_bits(self):
        h, core, c = generate(BITS, "bits.pkt")
        out = self.build_and_run({"bits_gen.h": h, "bits_core.h": core, "bits_gen.c": c,
                                  "t.c": BITS_TEST},
                                 ["t.c", "bits_gen.c"])
        self.assertEqual(out.strip(), "ok")

    def test_named(self):
        s = parse(DEMO)
        check(s)
        h, core, c = emit(lower(s, "demo.pkt"), "demo_codec")
        test = DEMO_TEST.replace('#include "demo_gen.h"', '#include "demo_codec.h"', 1)
        out = self.build_and_run({"demo_codec.h": h, "demo_codec_core.h": core,
                                  "demo_codec.c": c, "t.c": test},
                                 ["t.c", "demo_codec.c"])
        self.assertEqual(out.strip(), "ok")

    def run_example(self, proto: str):
        files = example_files(proto)
        sources = [n for n in files if n.endswith("_gen.c") or n == f"test_{proto}.c"]
        out = self.build_and_run(files, sources)
        self.assertEqual(out.strip(), "ok")

    def test_tftp(self):
        self.run_example("tftp")

    def test_pcp(self):
        self.run_example("pcp")

    def test_ntp(self):
        self.run_example("ntp")

    def test_stun(self):
        self.run_example("stun")

    def test_stun_nat(self):
        self.run_example("stun_nat")


@unittest.skipUnless(HAVE_FUZZ_CC, f"{FUZZ_CC or 'clang'} not available")
class Bpf(unittest.TestCase):
    """The core header must build for BPF with no calls out of the object
    (libc, or the compiler's own memcpy and memset)."""

    def bpf(self, name: str, text: str):
        s = parse(text)
        check(s)
        proto = lower(s, f"{name}.pkt")
        h, core, _ = emit(proto)
        self.probe(name, proto, {f"{name}_gen.h": h, f"{name}_core.h": core})

    def probe(self, name: str, proto, files: dict[str, str]):
        e = Emitter(proto)
        probe = [f'#include "{name}_core.h"',
                 "int probe(const uint8_t *buf, size_t len, uint8_t *out) {",
                 "    int n = 0;",
                 f"    struct {name}_wr w = {{ out, 0, {name.upper()}_CAP }};"]
        if e.core:
            probe.append(f"    struct {name}_mark mark;")
        for st in proto.structs:
            s = f"{name}_{st.name}"
            if st.is_message:
                probe.append(f"    {{ struct {e.tname(st.name, True)} m; "
                             f"n += {s}_core_decode(&m, buf, len); }}")
            # every writer, on a zeroed struct
            probe.append(f"    {{ struct {s} v = {{}};")
            if st.name not in e.core:
                probe.append(f"      n += {s}_write(&w, &v);")
            for op in st.ops:
                if e.has_view(op):
                    probe += [f"      n += {s}_{op.field}_begin(&w, &v, &mark);",
                              f"      n += {s}_{op.field}_end(&w, &v, &mark);"]
            probe.append("    }")
        probe += ["    return n + (int)w.off;", "}"]
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            for fname, text in files.items():
                (d / fname).write_text(text)
            (d / "probe.c").write_text(e.base_names("\n".join(probe) + "\n"))
            build = subprocess.run([FUZZ_CC, "-std=c23", "-O2", "--target=bpf",
                                    "-ffreestanding", "-Wall", "-Wextra", "-Werror",
                                    "-S", "probe.c", "-o", "-"],
                                   cwd=d, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            asm = build.stdout
            self.assertEqual(re.findall(r"call\s+[A-Za-z_]\w*", asm), [])
            self.assertEqual(re.findall(r"\.globl\s+(\w+)", asm), ["probe"])

    def test_tftp(self):
        self.bpf("tftp", (ROOT / "examples/tftp/tftp.pkt").read_text())

    def test_pcp(self):
        self.bpf("pcp", (ROOT / "examples/pcp/pcp.pkt").read_text())

    def test_ntp(self):
        self.bpf("ntp", (ROOT / "examples/ntp/ntp.pkt").read_text())

    def test_stun(self):
        self.bpf("stun", (ROOT / "examples/stun/stun.pkt").read_text())

    def test_stun_nat(self):
        s = pktc.load(ROOT / "examples/stun_nat/stun_nat.pkt")
        proto = lower(s, "stun_nat.pkt", lower(s.base, s.base_source))
        self.probe("stun_nat", proto, example_files("stun_nat"))

    def test_demo(self):
        self.bpf("demo", DEMO)

    def test_bits(self):
        self.bpf("bits", BITS)


# A base with an attribute framing, and an extension adding an attribute
# type, a message using a base struct, and a switch over the base's enum
# with an arm for the added value.
EXT_BASE = """
protocol base;
enum Type : u16 { NAME = 1, PAIR = 2 }
struct Pair { a: u8; b: u8; }
struct Attr { type: Type; length: u16; value: u8[length] pad 4; }
message Msg { attrs: Attr[..]; }
message PairOnly { pair: Pair; }
"""
EXT = """
protocol ext;
extend "base.pkt";
extend enum Type { FLAGS = 3 }
message Flags { _: u6 = 0; up: u1; down: u1; pair: Pair; }
message Tagged { type: Type; body: switch (type) { FLAGS => Bits, _ => u8[..], }; }
struct Bits { on: u8; }
"""
EXT_TEST = r"""
#include <stdio.h>
#include <string.h>
#include "ext_core.h"

int main(void) {
    /* an extension value written into a base attribute, with both writers
     * on the base's cursor */
    uint8_t buf[64];
    struct base_wr w = { buf, 0, sizeof buf };
    struct base_attr attr = { .type = EXT_TYPE_FLAGS };
    struct ext_flags flags = { .up = 1, .down = 0, .pair = { 7, 9 } };
    struct base_mark mark;
    if (base_attr_value_begin(&w, &attr, &mark) != BASE_OK ||
        ext_flags_write(&w, &flags) != BASE_OK ||
        base_attr_value_end(&w, &attr, &mark) != BASE_OK)
        return 1;
    static const uint8_t want[] = { 0, 3, 0, 3, 2, 7, 9, 0 };
    if (w.off != sizeof want || memcmp(buf, want, sizeof want) != 0)
        return 2;

    struct base_msg msg;
    if (base_msg_decode(&msg, buf, w.off) != BASE_OK)
        return 3;
    struct base_attr_iter it;
    struct base_attr got;
    base_attr_iter_init(&it, &msg.attrs);
    if (!base_attr_iter_next(&it, &got) || got.type != EXT_TYPE_FLAGS)
        return 4;
    struct ext_flags back;
    if (ext_flags_decode(&back, got.value.ptr, got.value.len) != BASE_OK ||
        back.up != 1 || back.down != 0 || back.pair.a != 7 || back.pair.b != 9)
        return 5;

    struct ext_tagged tagged;
    static const uint8_t t[] = { 0, 3, 5 };
    if (ext_tagged_decode(&tagged, t, sizeof t) != BASE_OK ||
        tagged.body.bits.on != 5 || ext_tagged_encoded_size(&tagged) != 3)
        return 6;
    puts("ok");
    return 0;
}
"""


class Extend(unittest.TestCase):
    """An extension's code compiles and works on its base's generated code."""

    def generate(self, d: pathlib.Path, fuzz: bool = False) -> None:
        (d / "base.pkt").write_text(EXT_BASE)
        (d / "ext.pkt").write_text(EXT)
        for schema in ("base.pkt", "ext.pkt"):
            _, files = compile_schema(d / schema, fuzz)
            for name, text in files.items():
                (d / name).write_text(text)

    def cc(self, cc: str, d: pathlib.Path, *args: str) -> subprocess.CompletedProcess:
        return subprocess.run([cc, *CFLAGS, *args], cwd=d, capture_output=True, text=True)

    @unittest.skipUnless(HAVE_CC, f"{CC} not available")
    def test_runs(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            self.generate(d)
            (d / "t.c").write_text(EXT_TEST)
            build = self.cc(CC, d, *SANITIZE, "t.c", "ext_gen.c", "base_gen.c", "-o", "t")
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run(["./t"], cwd=d, capture_output=True, text=True)
            self.assertEqual((run.returncode, run.stdout.strip()), (0, "ok"))

    @unittest.skipUnless(HAVE_CC, f"{CC} not available")
    def test_other_base(self):
        """Built against another version of the base, it fails to compile."""
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            self.generate(d)
            (d / "base.pkt").write_text(EXT_BASE.replace("b: u8;", "b: u16;"))
            _, files = compile_schema(d / "base.pkt")
            (d / "base_core.h").write_text(files["base_core.h"])
            build = self.cc(CC, d, "-c", "ext_gen.c", "-o", "/dev/null")
            self.assertNotEqual(build.returncode, 0)
            self.assertIn("base_core.h is not the one ext.pkt was generated against", build.stderr)

    @unittest.skipUnless(HAVE_FUZZ_CC, f"{FUZZ_CC or 'clang'} not available")
    def test_bpf(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            self.generate(d)
            (d / "probe.c").write_text("\n".join([
                '#include "ext_core.h"',
                "int probe(const uint8_t *buf, size_t len, uint8_t *out) {",
                "    struct ext_flags f;",
                "    struct ext_tagged_core t;",
                "    struct base_wr w = { out, 0, BASE_CAP };",
                "    int n = ext_flags_core_decode(&f, buf, len);",
                "    n += ext_tagged_core_decode(&t, buf, len);",
                "    n += ext_flags_write(&w, &f);",
                "    return n + (int)w.off;",
                "}", ""]))
            build = self.cc(FUZZ_CC, d, "-O2", "--target=bpf", "-ffreestanding", "-S",
                            "probe.c", "-o", "-")
            self.assertEqual(build.returncode, 0, build.stderr)
            self.assertNotIn("call", build.stdout)

    @unittest.skipUnless(HAVE_FUZZ_CC, f"{FUZZ_CC or 'clang'} not available")
    def test_fuzz(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            self.generate(d, fuzz=True)
            build = self.cc(FUZZ_CC, d, "-g", "-fsanitize=fuzzer,address,undefined",
                            "ext_fuzz.c", "ext_gen.c", "-o", "fuzz")
            self.assertEqual(build.returncode, 0, build.stderr)
            if FUZZ_SECONDS:
                run = subprocess.run(["./fuzz", f"-max_total_time={FUZZ_SECONDS}"],
                                     cwd=d, capture_output=True, text=True)
                self.assertEqual(run.returncode, 0, run.stderr[-3000:])

@unittest.skipUnless(HAVE_FUZZ_CC, f"{FUZZ_CC or 'fuzzing'} not available")
class Fuzz(unittest.TestCase):
    """Generate each protocol's libFuzzer harness and run it briefly (or,
    with PKTC_FUZZ_SECONDS=0, only build it). The encode-side recipes
    reach deep structure within seconds."""

    def fuzz(self, files: dict[str, str], harness: str, gen: str):
        with tempfile.TemporaryDirectory() as tmp:
            d = pathlib.Path(tmp)
            for name, text in files.items():
                (d / name).write_text(text)
            build = subprocess.run(
                [FUZZ_CC, *CFLAGS, "-g", "-fsanitize=fuzzer,address,undefined",
                 harness, gen, "-o", "fuzz"], cwd=d, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            if FUZZ_SECONDS == 0:
                return
            run = subprocess.run(
                ["./fuzz", f"-max_total_time={FUZZ_SECONDS}", "-max_len=1200"],
                cwd=d, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr[-3000:])

    def fuzz_text(self, name: str, text: str):
        s = parse(text)
        check(s)
        proto = lower(s, f"{name}.pkt")
        h, core, c = emit(proto)
        self.fuzz({f"{name}_gen.h": h, f"{name}_core.h": core, f"{name}_gen.c": c,
                   f"{name}_fuzz.c": emit_fuzz(proto)},
                  f"{name}_fuzz.c", f"{name}_gen.c")

    def test_tftp(self):
        self.fuzz_text("tftp", (ROOT / "examples/tftp/tftp.pkt").read_text())

    def test_pcp(self):
        self.fuzz_text("pcp", (ROOT / "examples/pcp/pcp.pkt").read_text())

    def test_ntp(self):
        self.fuzz_text("ntp", (ROOT / "examples/ntp/ntp.pkt").read_text())

    def test_stun(self):
        self.fuzz_text("stun", (ROOT / "examples/stun/stun.pkt").read_text())

    def test_stun_nat(self):
        self.fuzz(example_files("stun_nat"), "stun_nat_fuzz.c", "stun_nat_gen.c")

    def test_demo(self):
        self.fuzz_text("demo", DEMO)

    def test_bits(self):
        self.fuzz_text("bits", BITS)


if __name__ == "__main__":
    unittest.main()
