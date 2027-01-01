"""Emit: IR -> <proto>_gen.h and <proto>_gen.c (or <name>.h and <name>.c)."""
import hashlib
import re
from string import Template

from ir import (Proto, StructDecl, EnumDecl, Group, Bits, Cstr, Rest, Bytes, Fixed, Sub,
                List, Dispatch, render_int)

WIDTH = 79


def c_uint(bits: int) -> str:
    """Smallest uintN_t holding `bits` bits."""
    return "uint8_t" if bits <= 8 else "uint16_t" if bits <= 16 else "uint32_t"


def c_int(bits: int) -> str:
    """Smallest intN_t holding `bits` bits."""
    return c_uint(bits)[1:]


def c_bits(bits: int) -> int:
    return 8 if bits <= 8 else 16 if bits <= 16 else 32


# ---- formatting helpers -------------------------------------------------------

def sig(head: str, params: list[str], end: str) -> str:
    """`head(a, b, ...)end`, wrapped at WIDTH with parameters aligned after '('."""
    one = f"{head}({', '.join(params)}){end}"
    if len(one) <= WIDTH:
        return one
    indent = " " * (len(head) + 1)
    lines, cur = [], f"{head}({params[0]}"
    for i, p in enumerate(params[1:], 2):
        tail = f"){end}" if i == len(params) else ","
        if len(cur) + 2 + len(p) + len(tail) <= WIDTH:
            cur += ", " + p
        else:
            lines.append(cur + ",")
            cur = indent + p
    lines.append(cur + f"){end}")
    if all(len(l) <= WIDTH for l in lines):
        return "\n".join(lines)
    # Aligned after '(' does not fit: break after '(' and indent by 4.
    return f"{head}(\n" + join_wrapped("    ", params, ", ", f"){end}")


def sum_expr(lead: str, terms: list[str], end: str) -> str:
    """`<lead>a + b + c<end>`, one term per line if it does not fit."""
    one = f"{lead}{' + '.join(terms)}{end}"
    if len(one) <= WIDTH:
        return one
    pad = " " * (len(lead) - 2)  # operands line up under the first term
    return "\n".join([f"{lead}{terms[0]}"] + [f"{pad}+ {t}" for t in terms[1:]]) + end


def join_wrapped(lead: str, terms: list[str], sep: str, end: str) -> str:
    """`<lead>a<sep>b<sep>c<end>`, wrapped at WIDTH with terms aligned after lead."""
    lines, cur = [], lead + terms[0]
    for i, t in enumerate(terms[1:], 2):
        tail = end if i == len(terms) else sep.rstrip()
        if len(cur) + len(sep) + len(t) + len(tail) <= WIDTH:
            cur += sep + t
        else:
            lines.append(cur + sep.rstrip())
            cur = " " * len(lead) + t
    return "\n".join(lines + [cur + end])


def fold(terms: list[int | str]) -> list[str]:
    """Add up the constant terms and put them first: [2, 'x', 4] -> ['6', 'x']."""
    fixed = sum(t for t in terms if isinstance(t, int))
    return ([str(fixed)] if fixed else []) + [t for t in terms if isinstance(t, str)]


def rule(title: str) -> str:
    head = f"/* ---- {title} "
    return head + "-" * max(4, WIDTH - len(head) - 3) + " */"


def decl_comment(decl: tuple[str, list[str]]) -> str:
    """The schema declaration as a comment, one field per line if it is long."""
    head, fields = decl
    one = f"/* {head} {{ {' '.join(fields)} }} */"
    if len(one) <= WIDTH:
        return one
    return "\n".join([f"/* {head} {{", *[f" *     {f}" for f in fields], " * } */"])


def table(rows: list[tuple[str, str]], sep: str) -> list[str]:
    """Align the second column of rows: `a<pad>sep b`."""
    w = max(len(a) for a, _ in rows)
    return [f"{a.ljust(w)}{sep}{b}" for a, b in rows]


def finish(lines: list[str], macro: str, last: str) -> list[str]:
    """Turn a trailing `    MACRO(expr);` into `    return expr;`, else append `last`."""
    if lines:
        m = re.fullmatch(rf"    {macro}\((.*)\);", lines[-1])
        if m:
            return lines[:-1] + [f"    return {m[1]};"]
    return lines + [last]


HASH_LINE = "constexpr uint64_t {P}_SCHEMA_HASH = {hash};"


def core_hash(core: str) -> str:
    """64 bits identifying a core header, over its text without the line
    that carries them."""
    return "0x" + hashlib.sha256(core.encode()).hexdigest()[:16]


def file_names(proto: str, name: str | None = None) -> tuple[str, str, str, str]:
    """Output file names: (header, core header, source, fuzz harness). By
    default <proto>_gen.h, <proto>_core.h, <proto>_gen.c and <proto>_fuzz.c;
    with a name, <name>.h, <name>_core.h, <name>.c and <name>_fuzz.c. C names
    don't depend on them."""
    if name is None:
        return f"{proto}_gen.h", f"{proto}_core.h", f"{proto}_gen.c", f"{proto}_fuzz.c"
    return f"{name}.h", f"{name}_core.h", f"{name}.c", f"{name}_fuzz.c"


class Emitter:
    def __init__(self, proto: Proto, name: str | None = None):
        self.proto = proto
        self.h_file, self.core_file, self.c_file, self.fuzz_file = file_names(proto.name, name)
        self.p = proto.name.lower()
        self.P = proto.name.upper()
        self.base = Emitter(proto.base) if proto.base else None
        if self.base:
            self.base_core, self.base_used = self.base.core_text()
        ops = [op for st in proto.structs for op in st.ops]
        self.uses_cstr = any(isinstance(op, Cstr) for op in ops)
        self.uses_bytes = any(isinstance(op, (Rest, Bytes)) or
                              isinstance(op, Dispatch) and op.fallback for op in ops)
        # Structs holding a view, directly or nested: decode reads them into a
        # core struct of offsets first, then turns the offsets into pointers.
        self.core = set()
        for st in proto.structs:  # dependencies first
            if any(self.has_view(op) for op in st.ops):
                self.core.add(st.name)

    def has_view(self, op) -> bool:
        match op:
            case Cstr() | Rest() | Bytes() | List():
                return True
            case Sub():
                return op.struct in self.core
            case Dispatch():
                return op.fallback or any(a.struct in self.core for a in op.arms)
        return False

    def sname(self, name: str) -> str:
        """C name of a struct: the base's, for a struct from the base."""
        b = self.base
        return f"{b.p}_{name}" if b and name in b.struct_names() else f"{self.p}_{name}"

    def struct_names(self) -> set[str]:
        return {st.name for st in self.proto.structs}

    def ename(self, enum: str) -> str:
        """C name of an enum: the base's, for an enum from the base."""
        b = self.base
        return f"{b.p}_{enum}" if b and enum in b.enum_names() else f"{self.p}_{enum}"

    def enum_names(self) -> set[str]:
        return {e.name for e in self.proto.enums}

    def econst(self, enum: str, tag: str) -> str:
        """C name of an enum value: the extension's for a value it adds."""
        b = self.base
        added = {t for t, _ in self.proto.added.get(enum, [])}
        P = b.P if b and enum in b.enum_names() and tag not in added else self.P
        return f"{P}_{enum.upper()}_{tag}"

    def tag(self, d: Dispatch, expr: str) -> str:
        """What a switch on d switches on: the tag, or its integer value if
        this extension added values to its enum, which are not the enum's
        own enumerators."""
        if d.enum not in self.proto.added:
            return expr
        width = next(e.width for e in self.base.proto.enums if e.name == d.enum)
        return f"({c_uint(width)}){expr}"

    def tname(self, name: str, core: bool = False) -> str:
        """C name of a schema struct: its core struct if core and it has one."""
        return f"{self.p}_{name}_core" if core and name in self.core else self.sname(name)

    def base_size(self, name: str) -> int | None:
        """The fixed size of a base struct, which is all an extension can
        use: the base's size functions are static."""
        b = self.base
        st = next((st for st in b.proto.structs if st.name == name), None) if b else None
        return st.min_size if st else None

    def t(self, text: str, **kw) -> str:
        return Template(text).substitute(p=self.p, P=self.P, **kw)

    # ---- header ----------------------------------------------------------

    def header(self) -> str:
        guard = f"{self.P}_GEN_H"
        out = [f"/* Generated from {self.proto.source} -- do not edit. */",
               f"#ifndef {guard}", f"#define {guard}", "",
               "#include <stdbool.h>", "#include <stddef.h>", "#include <stdint.h>", ""]
        b = self.base
        if b:
            out += [f'#include "{b.h_file}"', ""]
        else:
            out.append(self.t(H_STATUS))
        if self.proto.consts:
            types = table([(f"constexpr {c_uint(bits)}", f"{self.P}_{n}")
                           for n, bits, _ in self.proto.consts], " ")
            rows = table([(t, f" = {v};") for t, (_, _, v) in zip(types, self.proto.consts)], "")
            out += [f"/* Constants from {self.proto.source}. */", *rows, ""]
        out += [self.h_enum(e) for e in self.proto.enums]
        for name, variants in self.proto.added.items():
            e = next(e for e in b.proto.enums if e.name == name)
            t = f"enum {b.p}_{name}"
            rows = [f"constexpr {t} {self.P}_{name.upper()}_{v} = ({t}){n};"
                    for v, n in variants]
            rows = [r if len(r) <= WIDTH else r.replace(" = ", " =\n    ", 1) for r in rows]
            out += [f"/* Values added to {e.decl.split(' :')[0]}. */", *rows, ""]
        if self.uses_cstr and not (b and b.uses_cstr):
            out.append(self.t(H_CSTR))
        if self.uses_bytes and not (b and b.uses_bytes):
            out.append(self.t(H_BYTES))
        for st in self.proto.structs:
            out.append(self.h_struct(st))
            if st.is_message:
                out.append(self.h_sizes(st))
            if st.is_list_elem:
                out.append(self.t(H_LIST, s=st.name, S=st.schema_name))
        for st in self.proto.structs:
            if st.is_message:
                out.append(self.h_message_api(st))
        for st in self.proto.structs:
            if st.is_list_elem:
                out.append(self.h_iter_api(st))
        if self.uses_cstr and not (b and b.uses_cstr):
            out.append(self.t(H_CSTR_MACRO))
        out.append("#endif")
        return "\n".join(out) + "\n"

    def h_enum(self, e: EnumDecl) -> str:
        rows = [(f"    {self.P}_{e.name.upper()}_{v}", f" {n},") for v, n in e.variants]
        return "\n".join([f"/* {e.decl} */",
                          f"enum {self.p}_{e.name} : {c_uint(e.width)} {{",
                          *table(rows, " ="), "};", ""])

    def member_type(self, op, core: bool = False) -> str:
        p = self.p
        match op:
            case Cstr() | Rest() | Bytes() | List() if core:
                return f"struct {p}_span"
            case Bits(signed=True):
                return c_int(op.width)
            case Bits(enum=None):
                return c_uint(op.width)
            case Bits():
                return f"enum {self.ename(op.enum)}"
            case Cstr():
                return f"struct {p}_cstr"
            case Rest() | Bytes():
                return f"struct {p}_bytes"
            case Sub():
                return f"struct {self.tname(op.struct, core)}"
            case List():
                return f"struct {p}_{op.elem}_list"
        raise AssertionError(op)

    def h_struct(self, st: StructDecl, core: bool = False) -> str:
        p = self.p
        tags = {op.tag: op.field for op in st.ops if isinstance(op, Dispatch)}
        comment = (f"/* {st.schema_name} with offsets into the decoded buffer for views. */"
                   if core else decl_comment(st.decl))
        out = [comment, f"struct {self.tname(st.name, core)} {{"]
        for op in st.ops:
            match op:
                case Group():
                    for b in op.bits:
                        if b.field is None:
                            continue
                        line = f"    {self.member_type(b)} {b.field};"
                        if b.field in tags:
                            line += f"  /* selects {tags[b.field]} */"
                        out.append(line)
                case Fixed(field=None):
                    pass
                case Fixed():
                    out.append(f"    {c_uint(8 * op.elem)} {op.field}[{op.count}];")
                case Dispatch():
                    arms = [(f"struct {self.tname(a.struct, core)}", a.member, ", ".join(a.tags))
                            for a in op.arms]
                    if op.fallback:
                        arms.append((f"struct {p}_{'span' if core else 'bytes'}", "unknown",
                                     "any other value"))
                    rows = table([(f"        {t}", f" {m};") for t, m, _ in arms], "")
                    rows = table([(r, "  /* ") for r in rows], "")
                    rows = [self.join_wrapped(r, c.split(", "), ", ", " */")
                            for r, (_, _, c) in zip(rows, arms)]
                    out += ["    union {", *rows, f"    }} {op.field};"]
                case _:
                    out.append(f"    {self.member_type(op, core)} {op.field};")
        out += ["};", ""]
        return "\n".join(out)

    def h_sizes(self, st: StructDecl) -> str:
        m = f"{self.P}_{st.name.upper()}"
        if st.max_declared:
            comment = [f"/* Size limits of an encoded {st.schema_name}, in bytes. Decode and "
                       "encode", f" * reject a {st.schema_name} larger than {m}_MAX_SIZE. */"]
        else:
            comment = [f"/* Size limits of an encoded {st.schema_name}, in bytes. */"]
        rows = [(f"constexpr size_t {m}_MIN_SIZE", f" = {st.min_size};")]
        if st.max_size is not None:
            rows.append((f"constexpr size_t {m}_MAX_SIZE", f" = {st.max_size};"))
        return "\n".join([*comment, *table(rows, ""), ""])

    def h_message_api(self, st: StructDecl) -> str:
        p, m = self.p, f"{self.p}_{st.name}"
        return "\n".join([
            f"/* Decode one {st.schema_name}. Views in *out borrow buf: keep buf alive and",
            " * unchanged while using them. */",
            self.sig(f"{p}_status {m}_decode",
                [f"struct {m} *out", "const uint8_t *buf", "size_t len"], ";"),
            "",
            f"/* Encode into buf[0..cap). On {self.P}_OK, *written is the encoded length.",
            " * Views in *in must not overlap buf. */",
            self.sig(f"{p}_status {m}_encode",
                [f"const struct {m} *in", "uint8_t *buf", "size_t cap", "size_t *written"], ";"),
            "",
            *self.wrap_comment(f"Exact number of bytes {m}_encode will write, if it succeeds."),
            self.sig(f"size_t {m}_encoded_size", [f"const struct {m} *in"], ";"),
            ""])

    def wrap_comment(self, text: str) -> list[str]:
        """A one-sentence comment, on two lines if it does not fit on one."""
        one = f"/* {text} */"
        if len(one) <= WIDTH:
            return [one]
        words = text.split(" ")
        # at least one word goes on the second line, with the closing */
        first = next(i for i in range(len(words) - 1, 0, -1)
                     if len("/* " + " ".join(words[:i])) <= WIDTH)
        return ["/* " + " ".join(words[:first]), " * " + " ".join(words[first:]) + " */"]

    def h_iter_api(self, st: StructDecl) -> str:
        s = f"{self.p}_{st.name}"
        return "\n".join([
            f"/* Iterate a decoded {st.schema_name}[..]. Decode already validated it,",
            " * so next() only returns false at the end. */",
            self.sig(f"void {s}_iter_init", [f"struct {s}_iter *it", f"const struct {s}_list *list"], ";"),
            self.sig(f"bool {s}_iter_next", [f"struct {s}_iter *it", f"struct {s} *out"], ";"),
            ""])

    # ---- core header ---------------------------------------------------------

    def core_header(self, friendly: str) -> tuple[str, set[str]]:
        """The core header, and the primitives it defines: those its own
        code calls, and those the friendly layer's code (friendly) calls,
        but for turning offsets into pointers."""
        guard, src = f"{self.P}_CORE_H", self.proto.source
        P = self.base.P if self.base else self.P  # the runtime's, which a program sets
        body = []
        for st in self.proto.structs:
            kind = "message" if st.is_message else "struct"
            body += [rule(f"{kind} {st.schema_name}"), "", self.core_struct(st)]
            if st.is_list_elem:
                body += [rule(f"{st.schema_name}[..]"), "", self.core_list(st)]
        body = "\n".join(body)
        used = self.used(body + friendly, set()) - {"ptr"}
        out = [f"/* Generated from {src} -- do not edit.",
               " *",
               f" * The layer under {self.c_file}: decoding, with views as offsets into the",
               " * buffer rather than pointers, and the write cursor. It is not a stable API",
               " * and may change in any pktc release. A BPF program can include it directly:",
               f" * built for BPF, every read and write is masked to {P}_CAP, a power of",
               " * two the program may define first (default 2048). The buffer must hold",
               f" * {P}_CAP bytes, and longer messages are rejected, as are lists of more",
               f" * than {P}_LIST_MAX elements (default 32), which keeps each loop within",
               " * what the verifier explores.",
               " */",
               f"#ifndef {guard}", f"#define {guard}", ""]
        b = self.base
        if b:
            out += [f'#include "{b.core_file}"', f'#include "{self.h_file}"', "",
                    f"static_assert({b.P}_SCHEMA_HASH == {core_hash(self.base_core)},",
                    f'              "{b.core_file} is not the one {self.proto.source} '
                    'was generated against");', ""]
            used -= self.base_used
            if used or self.core and not b.core:
                out += [rule("wire primitives"), ""]
            if self.core and not b.core:
                out += [self.t(C_SPAN), self.t(C_MARK)]
        else:
            out += [f'#include "{self.h_file}"', "",
                    "/* Identifies this header, for schemas that extend this one. */",
                    HASH_LINE, "",
                    self.t(H_CORE_MACROS),
                    rule("wire primitives"), "", self.t(C_RD_CURSOR), self.t(C_WR_CURSOR)]
            if self.core:
                out += [self.t(C_SPAN), self.t(C_MARK)]
        out += [texts for k, texts in self.primitive_texts() if k in used]
        out += [body, "#endif"]
        text = "\n".join(out).rstrip("\n") + "\n"
        if not b:
            text = text.replace(HASH_LINE, HASH_LINE.format(
                P=self.P, hash=core_hash(self.unnamed(text.replace(HASH_LINE + "\n", "")))))
        return text, used

    def unnamed(self, core: str) -> str:
        """core with the generated files' names taken out, which --name
        changes without changing the code."""
        for i, f in enumerate((self.h_file, self.core_file, self.c_file)):
            core = core.replace(f, f"<file {i}>")
        return core

    def core_text(self) -> tuple[str, set[str]]:
        """What the core header's hash covers, and the primitives in it."""
        text, used = self.core_header(self.source_body())
        text = "\n".join(l for l in text.split("\n")
                         if not l.startswith(f"constexpr uint64_t {self.P}_SCHEMA_HASH"))
        return self.unnamed(text), used

    def sig(self, head: str, params: list[str], end: str) -> str:
        r = self.base_names
        return sig(r(head), [r(p) for p in params], end)

    def sum_expr(self, lead: str, terms: list[str], end: str) -> str:
        r = self.base_names
        return sum_expr(r(lead), [r(t) for t in terms], end)

    def join_wrapped(self, lead: str, terms: list[str], sep: str, end: str) -> str:
        r = self.base_names
        return join_wrapped(r(lead), [r(t) for t in terms], sep, end)

    def base_names(self, text: str) -> str:
        """text with the base's names for what an extension takes from its
        base: the runtime and the base's primitives. The extension's code is
        generated as any schema's is, then renamed."""
        b = self.base
        if not b:
            return text
        lower = ["status", "rd", "wr", "n_", "more"]
        lower += ["span", "mark"] if b.core else []
        lower += ["bytes"] if b.uses_bytes else []
        lower += ["cstr"] if b.uses_cstr else []
        upper = ["OK", "INVALID", "NOSPACE", "CAP", "LIST_MAX", "INLINE", "AT", "REPEAT"]
        upper += ["CSTR"] if b.uses_cstr else []
        lower += [k for k in self.base_used if not k.isupper()]
        upper += [k for k in self.base_used if k.isupper()]
        text = re.sub(rf"\b{self.p}_({'|'.join(map(re.escape, lower))})\b", rf"{b.p}_\1", text)
        return re.sub(rf"\b{self.P}_({'|'.join(map(re.escape, upper))})\b", rf"{b.P}_\1", text)

    def core_struct(self, st: StructDecl) -> str:
        p, P, s = self.p, self.P, f"{self.p}_{st.name}"
        out = [self.h_struct(st, core=True)] if st.name in self.core else []
        for op in st.ops:
            if isinstance(op, Dispatch):
                out.append(self.core_dispatch(st, op))
        lines = []
        for i, op in enumerate(st.ops):
            lines += self.read(op, st, f"bits{i}")
        out += [self.sig(f"{P}_INLINE bool {s}_read",
                    [f"struct {p}_rd *r", f"struct {self.tname(st.name, True)} *out"], " {"),
                *finish(lines, f"{P}_CHECK", "    return true;"), "}", ""]
        if st.is_message:
            out.append(self.core_message(st))
        out += self.core_encode(st)
        return "\n".join(out)

    def core_encode(self, st: StructDecl) -> list[str]:
        """Writers for st: _write if no field holds a view, else _begin and
        _end for each field that does, writing the other fields around
        them."""
        p, P, s = self.p, self.P, f"{self.p}_{st.name}"
        out = [self.dispatch_write(st, op, core=True) for op in st.ops
               if isinstance(op, Dispatch) and not self.has_view(op)]
        if st.name not in self.core:
            lines = [l for op in st.ops for l in self.write(op, st)]
            out += [self.sig(f"{P}_INLINE {p}_status {s}_write",
                        [f"struct {p}_wr *w", f"const struct {s} *in"], " {"),
                    *finish(lines or ["    (void)w;", "    (void)in;"], f"{P}_TRY",
                            f"    return {P}_OK;"), "}", ""]
            return out
        views = [i for i, op in enumerate(st.ops) if self.has_view(op)]
        params = [f"struct {p}_wr *w", f"const struct {s} *in", f"struct {p}_mark *mark"]
        prev = -1
        for n, i in enumerate(views):
            op = st.ops[i]
            lines = []
            for j in range(prev + 1, i):
                other = st.ops[j]
                if isinstance(other, Group) and any(b.length_of == op.field
                                                    for b in other.bits):
                    lines.append("    mark->length_at = w->off;")
                lines += self.write(other, st, lengths=False)
            lines.append("    mark->start = w->off;")
            out += [self.sig(f"{P}_INLINE {p}_status {s}_{op.field}_begin", params, " {"),
                    *self.unused(lines), f"    return {P}_OK;", "}", ""]
            lines = self.end_lines(st, op)
            if n == len(views) - 1:
                lines += [l for j in range(i + 1, len(st.ops))
                          for l in self.write(st.ops[j], st)]
            out += [self.sig(f"{P}_INLINE {p}_status {s}_{op.field}_end", params, " {"),
                    *self.unused(lines), f"    return {P}_OK;", "}", ""]
            prev = i
        return out

    def unused(self, lines: list[str]) -> list[str]:
        """lines, after a (void) for each writer parameter they do not use."""
        used = " ".join(lines)
        return [f"    (void){v};" for v in ("w", "in", "mark")
                if not re.search(rf"\b{v}\b", used)] + lines

    def end_lines(self, st: StructDecl, op) -> list[str]:
        """What _end does for a field holding a view: fill in its length,
        then write its padding or NUL."""
        p, P, T = self.p, self.P, f"    {self.P}_TRY"
        if isinstance(op, Cstr):
            return [f"{T}({p}_wr_nul(w, mark->start));"]
        if not isinstance(op, Bytes) and not (isinstance(op, List) and op.sized):
            return []
        group, bits = next((g, b) for g in st.ops if isinstance(g, Group)
                           for b in g.bits if b.length_of == op.field)
        value = f"(uint32_t)len << {bits.shift}" if bits.shift else "(uint32_t)len"
        lines = ["    size_t len = w->off - mark->start;",
                 f"    if (len > {hex((1 << bits.width) - 1)})",
                 f"        return {P}_INVALID;",
                 f"    {p}_wr_{'put' if bits.width == 8 * group.size else 'or'}"
                 f"(w, mark->length_at, {value}, {group.size});"]
        if isinstance(op, Bytes) and op.pad > 1:
            lines.append(f"{T}({p}_wr_zero(w, {p}_pad_len(len, {op.pad})));")
        return lines

    def core_dispatch(self, st: StructDecl, d: Dispatch) -> str:
        p = self.p
        fn = f"{p}_{st.name}_{d.field}"
        default = (f"return {p}_rd_rest(r, &out->{d.field}.unknown);" if d.fallback
                   else "return false; /* unknown tag */")
        return "\n".join([
            self.sig(f"{self.P}_INLINE bool {fn}_read",
                [f"struct {p}_rd *r", f"struct {self.tname(st.name, True)} *out"], " {"),
            f"    switch ({self.tag(d, f'out->{d.tag}')}) {{",
            *self.cases(d, f"{{s}}_read(r, &out->{d.field}.{{m}})", default)])

    def core_list(self, st: StructDecl) -> str:
        p, s = self.p, f"{self.p}_{st.name}"
        left = f"{p}_rd_left(r)" + (f" / {st.min_size}" if st.min_size > 1 else "")
        return self.t(
            C_LIST_READ, s=st.name, S=st.schema_name, elem=self.tname(st.name, True),
            min=st.min_size, left=left,
            list_read=self.sig(f"{self.P}_INLINE bool {s}_list_read",
                          [f"struct {p}_rd *r", f"struct {p}_span *out"], " {"))

    def core_message(self, st: StructDecl) -> str:
        P, s = self.P, f"{self.p}_{st.name}"
        decode_max = ""
        if st.max_declared:
            decode_max = (f"    if (len > {P}_{st.name.upper()}_MAX_SIZE)\n"
                          f"        return {P}_INVALID;\n")
        return self.t(
            C_CORE_DECODE, s=s, S=st.schema_name, decode_max=decode_max,
            decode=self.sig(f"{P}_INLINE {self.p}_status {s}_core_decode",
                       [f"struct {self.tname(st.name, True)} *out", "const uint8_t *buf",
                        "size_t len"], " {"))

    # ---- source --------------------------------------------------------------

    def source_body(self) -> str:
        body = []
        for st in self.proto.structs:
            kind = "message" if st.is_message else "struct"
            body += [rule(f"{kind} {st.schema_name}"), "", self.c_struct(st)]
            if st.is_list_elem:
                body += [rule(f"{st.schema_name}[..]"), "", self.c_list(st)]
        return "\n".join(body)

    def source(self, body: str, core_used: set[str]) -> str:
        used = self.used(body, core_used | (self.base_used if self.base else set()))
        out = [f"/* Generated from {self.proto.source} -- do not edit. */",
               f'#include "{self.core_file}"', ""]
        if used:
            out += [rule("wire primitives"), "",
                    *[text for k, text in self.primitive_texts() if k in used]]
        out.append(body)
        return "\n".join(out).rstrip("\n") + "\n"

    def primitive_texts(self) -> list[tuple[str, str]]:
        return [(k, self.t(v)) for k, v in PRIMITIVES]

    def used(self, body: str, have: set[str]) -> set[str]:
        """Every primitive body calls, directly or through other primitives,
        except those in have (already emitted in the core header)."""
        texts = dict(self.primitive_texts())
        def called(k: str, text: str) -> bool:
            return f"{self.P if k.isupper() else self.p}_{k}(" in text
        used, changed = set(), True
        while changed:  # primitives call each other: repeat until nothing new
            search = body + "".join(texts[k] for k in used)
            new = {k for k in texts if k not in used and k not in have and called(k, search)}
            used |= new
            changed = bool(new)
        return used

    def c_struct(self, st: StructDecl) -> str:
        p, P, s = self.p, self.P, f"{self.p}_{st.name}"
        out = []
        if st.name in self.core:
            out += [self.sig(f"static void {s}_view",
                        ["const uint8_t *base", f"const struct {s}_core *in",
                         f"struct {s} *out"], " {"),
                    *self.view_body(st), "}", ""]
        for op in st.ops:
            if isinstance(op, Dispatch):
                if self.has_view(op):
                    out.append(self.dispatch_write(st, op, core=False))
                out.append(self.dispatch_size(st, op))

        if st.name in self.core:
            out += [self.sig(f"static {p}_status {s}_write",
                        [f"struct {p}_wr *w", f"const struct {s} *in"], " {"),
                    f"    struct {p}_mark mark;",
                    *[l for op in st.ops if self.has_view(op) for l in self.write_view(op, st)],
                    f"    return {P}_OK;", "}", ""]

        out += [self.sig(f"static size_t {s}_size", [f"const struct {s} *in"], " {"),
                *self.size_body(st), "}", ""]

        if st.is_message:
            out.append(self.c_message(st))
        return "\n".join(out)

    # ---- per-op code ---------------------------------------------------------

    def read(self, op, st: StructDecl, local: str) -> list[str]:
        p, C = self.p, f"    {self.P}_CHECK"
        match op:
            case Group():
                return self.read_group(op, local)
            case Cstr():
                return [f"{C}({p}_rd_cstr(r, &out->{op.field}));"]
            case Rest():
                return [f"{C}({p}_rd_rest(r, &out->{op.field}));"]
            case Bytes():
                lines = [f"{C}({p}_rd_bytes(r, &out->{op.field}, {op.field}_len));"]
                if op.pad > 1:
                    lines.append(f"{C}({p}_rd_skip(r, {p}_pad_len({op.field}_len, {op.pad})));")
                return lines
            case Fixed(field=None):
                return [f"{C}({p}_rd_skip(r, {op.elem * op.count}));"]
            case Fixed(elem=1):
                return [f"{C}({p}_rd_raw(r, out->{op.field}, {op.count}));"]
            case Fixed():
                return [f"    for (size_t i = 0; i < {op.count}; i++)",
                        f"    {C}({p}_rd_u{8 * op.elem}(r, &out->{op.field}[i]));"]
            case Sub():
                return [f"{C}({self.sname(op.struct)}_read(r, &out->{op.field}));"]
            case List(sized=True):
                sub = f"{op.field}_r"
                return [f"    struct {p}_rd {sub};",
                        f"{C}({p}_rd_sub(r, &{sub}, {op.field}_len));",
                        f"{C}({p}_{op.elem}_list_read(&{sub}, &out->{op.field}));"]
            case List():
                return [f"{C}({p}_{op.elem}_list_read(r, &out->{op.field}));"]
            case Dispatch():
                return [f"{C}({p}_{st.name}_{op.field}_read(r, out));"]
        raise AssertionError(op)

    def read_group(self, g: Group, local: str) -> list[str]:
        p, C = self.p, f"    {self.P}_CHECK"
        total, rd = 8 * g.size, f"{p}_rd_u{8 * g.size}"
        if all(b.field is None and b.const is None and b.length_of is None for b in g.bits):
            return [f"{C}({p}_rd_skip(r, {g.size}));"]
        if len(g.bits) == 1 and g.bits[0].field is not None and not g.bits[0].signed:
            return [f"{C}({rd}(r, &out->{g.bits[0].field}));"]
        if len(g.bits) == 1 and g.bits[0].length_of is not None:
            n = f"{g.bits[0].length_of}_len"
            return [f"    {c_uint(total)} {n};", f"{C}({rd}(r, &{n}));"]
        lines = [f"    {c_uint(total)} {local};", f"{C}({rd}(r, &{local}));"]
        for b in g.bits:
            shifted = f"{local} >> {b.shift}" if b.shift else local
            if b.shift + b.width == total:  # top bits: nothing above to mask off
                e = shifted
            elif b.shift:
                e = f"({shifted}) & {hex((1 << b.width) - 1)}"
            else:
                e = f"{local} & {hex((1 << b.width) - 1)}"
            if b.signed:
                lines.append(f"    out->{b.field} = ({self.member_type(b)}){p}_sext({e}, "
                             f"{b.width});")
            elif b.field is not None:
                lines.append(f"    out->{b.field} = ({self.member_type(b)})({e});")
            elif b.length_of is not None:
                t = c_uint(b.width)
                lines.append(f"    {t} {b.length_of}_len = ({t})({e});")
            elif b.const is not None:
                lines.append(f"{C}({e if e == local else f'({e})'} == "
                             f"{render_int(b.const)});")
        return lines

    def write(self, op, st: StructDecl, lengths: bool = True) -> list[str]:
        """Write op, a field holding no view, from in. Without lengths,
        length fields are written as zero, for _end to fill in. Fields
        holding views are written by write_view."""
        p, T = self.p, f"    {self.P}_TRY"
        match op:
            case Group():
                return self.write_group(op, st, lengths)
            case Fixed(field=None):
                return [f"{T}({p}_wr_zero(w, {op.elem * op.count}));"]
            case Fixed(elem=1):
                return [f"{T}({p}_wr_raw(w, in->{op.field}, {op.count}));"]
            case Fixed():
                return [f"    for (size_t i = 0; i < {op.count}; i++)",
                        f"    {T}({p}_wr_u{8 * op.elem}(w, in->{op.field}[i]));"]
            case Sub():
                return [f"{T}({self.sname(op.struct)}_write(w, &in->{op.field}));"]
            case Dispatch():
                return [f"{T}({p}_{st.name}_{op.field}_write(w, in));"]
        raise AssertionError(op)

    def write_view(self, op, st: StructDecl) -> list[str]:
        """Write a field holding a view from its pointers, between its
        _begin and _end. A length that cannot fit is INVALID before
        anything is written, as is a NUL in a cstr."""
        p, P, T = self.p, self.P, f"    {self.P}_TRY"
        f, s = op.field, f"{p}_{st.name}"
        lines = []
        match op:
            case Cstr() | Rest() | Bytes():
                body = [f"{T}({p}_wr_raw(w, in->{f}.ptr, in->{f}.len));"]
            case List():
                body = [f"{T}({p}_{op.elem}_list_write(w, &in->{f}));"]
            case Sub():
                body = [f"{T}({p}_{op.struct}_write(w, &in->{f}));"]
            case Dispatch():
                body = [f"{T}({s}_{f}_write(w, in));"]
        if isinstance(op, Bytes) or isinstance(op, List) and op.sized:
            bits = next(b for g in st.ops if isinstance(g, Group)
                        for b in g.bits if b.length_of == f)
            n = f"in->{f}.len" if isinstance(op, Bytes) else f"{p}_{op.elem}_list_size(&in->{f})"
            lines += [f"    if ({n} > {hex((1 << bits.width) - 1)})",
                      f"        return {P}_INVALID;"]
        return [*lines, f"{T}({s}_{f}_begin(w, in, &mark));", *body,
                f"{T}({s}_{f}_end(w, in, &mark));"]

    def write_group(self, g: Group, st: StructDecl, lengths: bool = True) -> list[str]:
        p, P, T = self.p, self.P, f"    {self.P}_TRY"
        total, wr, ct = 8 * g.size, f"{p}_wr_u{8 * g.size}", c_uint(8 * g.size)
        if all(b.field is None and b.const is None and
               (b.length_of is None or not lengths) for b in g.bits):
            return [f"{T}({p}_wr_zero(w, {g.size}));"]
        b = g.bits[0]
        if len(g.bits) == 1 and b.field is not None and b.width == c_bits(b.width):
            cast = f"({ct})" if b.signed else ""  # two's complement: well defined
            return [f"{T}({wr}(w, {cast}in->{b.field}));"]
        lists = {op.field: op for op in st.ops if isinstance(op, List)}
        lines, terms = [], []
        const = sum(b.const << b.shift for b in g.bits if b.const is not None)
        if const:
            terms.append(hex(const))
        for b in g.bits:
            mask = hex((1 << b.width) - 1)
            if b.field is not None:
                value = f"in->{b.field}"
                fits = b.width == c_bits(b.width)  # the C type cannot hold too large a value
            elif b.length_of is not None and not lengths:
                continue
            elif b.length_of in lists:
                value = f"{b.length_of}_len"
                lines.append(f"    size_t {value} = "
                             f"{p}_{lists[b.length_of].elem}_list_size(&in->{b.length_of});")
                fits = False
            elif b.length_of is not None:
                value = f"in->{b.length_of}.len"
                fits = False  # size_t
            else:
                continue
            if b.signed:
                if not fits:
                    lo = 1 << (b.width - 1)
                    lines += [f"    if ({value} < -{lo} || {value} > {lo - 1})",
                              f"        return {P}_INVALID;"]
                if b.shift + b.width != total:  # bits above: drop the sign extension
                    value = f"(({ct}){value} & {mask})"
            elif not fits:
                lines += [f"    if ({value} > {mask})",
                          f"        return {P}_INVALID;"]
            terms.append(f"(({ct}){value} << {b.shift})" if b.shift else value)
        lines.append(self.join_wrapped(f"{T}({wr}(w, ({ct})(", terms or ["0"], " | ", ")));"))
        return lines

    def view(self, member: str, struct: str | None) -> list[str]:
        """Turn in->member, a core struct or span, into out->member."""
        if struct is None:
            return [f"    out->{member}.ptr = {self.p}_ptr(base, in->{member}.off);",
                    f"    out->{member}.len = in->{member}.len;"]
        if struct in self.core:
            return [f"    {self.p}_{struct}_view(base, &in->{member}, &out->{member});"]
        return [f"    out->{member} = in->{member};"]

    def view_body(self, st: StructDecl) -> list[str]:
        p, P = self.p, self.P
        lines = []
        for op in st.ops:
            match op:
                case Group():
                    lines += [f"    out->{b.field} = in->{b.field};"
                              for b in op.bits if b.field is not None]
                case Fixed(field=None):
                    pass
                case Fixed():
                    lines += [f"    for (size_t i = 0; i < {op.count}; i++)",
                              f"        out->{op.field}[i] = in->{op.field}[i];"]
                case Cstr():
                    f = op.field
                    lines += [f"    out->{f}.ptr = (const char *){p}_ptr(base, in->{f}.off);",
                              f"    out->{f}.len = in->{f}.len;"]
                case Rest() | Bytes():
                    lines += self.view(op.field, None)
                case Sub():
                    lines += self.view(op.field, op.struct)
                case List():
                    f = op.field
                    lines += [f"    out->{f}.raw = {p}_ptr(base, in->{f}.off);",
                              f"    out->{f}.raw_len = in->{f}.len;",
                              f"    out->{f}.items = NULL;",
                              f"    out->{f}.count = 0;"]
                case Dispatch():
                    lines.append(f"    switch ({self.tag(op, f'in->{op.tag}')}) {{")
                    for a in op.arms:
                        lines += [f"    case {self.econst(op.enum, t)}:" for t in a.tags]
                        lines += ["    " + l for l in
                                  self.view(f"{op.field}.{a.member}", a.struct)]
                        lines.append("        break;")
                    lines.append("    default:")
                    if op.fallback:
                        lines += ["    " + l for l in self.view(f"{op.field}.unknown", None)]
                    lines += ["        break;", "    }"]
        return lines

    def size(self, op, st: StructDecl) -> list[int | str]:
        p = self.p
        match op:
            case Group():
                return [op.size]
            case Fixed():
                return [op.elem * op.count]
            case Cstr():
                return [f"{p}_cstr_size(&in->{op.field})"]
            case Bytes() if op.pad > 1:
                n = f"in->{op.field}.len"
                return [n, f"{p}_pad_len({n}, {op.pad})"]
            case Rest() | Bytes():
                return [f"in->{op.field}.len"]
            case Sub() if self.base_size(op.struct) is not None:
                return [self.base_size(op.struct)]
            case Sub():
                return [f"{p}_{op.struct}_size(&in->{op.field})"]
            case List():
                return [f"{p}_{op.elem}_list_size(&in->{op.field})"]
            case Dispatch():
                return [f"{p}_{st.name}_{op.field}_size(in)"]
        raise AssertionError(op)

    def size_body(self, st: StructDecl) -> list[str]:
        """Sum the field sizes, constants first."""
        terms = [t for op in st.ops for t in self.size(op, st)]
        lines = ["    (void)in;"] if all(isinstance(t, int) for t in terms) else []
        return lines + [self.sum_expr("    return ", fold(terms) or ["0"], ";")]

    # ---- switch, list and message functions ------------------------------------

    def cases(self, d: Dispatch, call: str, default: str) -> list[str]:
        lines = []
        for a in d.arms:
            lines += [f"    case {self.econst(d.enum, t)}:" for t in a.tags]
            size = self.base_size(a.struct) if call.startswith("{s}_size") else None
            lines.append(f"        return {size if size is not None else call.format(m=a.member, s=self.sname(a.struct))};")
        return lines + ["    default:", f"        {default}", "    }", "}", ""]

    def dispatch_write(self, st: StructDecl, d: Dispatch, core: bool) -> str:
        p, P = self.p, self.P
        s, fn = f"{p}_{st.name}", f"{p}_{st.name}_{d.field}"
        u = f"{d.field}.unknown"
        default = (f"return {p}_wr_raw(w, in->{u}.ptr, in->{u}.len);" if d.fallback
                   else f"return {P}_INVALID; /* unknown tag */")
        head = f"{P}_INLINE" if core else "static"
        return "\n".join([
            self.sig(f"{head} {p}_status {fn}_write", [f"struct {p}_wr *w", f"const struct {s} *in"], " {"),
            f"    switch ({self.tag(d, f'in->{d.tag}')}) {{",
            *self.cases(d, f"{{s}}_write(w, &in->{d.field}.{{m}})", default)])

    def dispatch_size(self, st: StructDecl, d: Dispatch) -> str:
        p, s, fn = self.p, f"{self.p}_{st.name}", f"{self.p}_{st.name}_{d.field}"
        default = (f"return in->{d.field}.unknown.len;" if d.fallback
                   else "return 0; /* unknown tag: encode fails */")
        return "\n".join([
            self.sig(f"static size_t {fn}_size", [f"const struct {s} *in"], " {"),
            f"    switch ({self.tag(d, f'in->{d.tag}')}) {{",
            *self.cases(d, f"{{s}}_size(&in->{d.field}.{{m}})", default)])

    def c_list(self, st: StructDecl) -> str:
        p, s = self.p, f"{self.p}_{st.name}"
        if st.name in self.core:
            next_read = "\n".join([f"    struct {s}_core core;",
                                   f"    if (!{s}_read(&r, &core))",
                                   "        return false;",
                                   f"    {s}_view(it->pos, &core, out);"])
        else:
            next_read = f"    if (!{s}_read(&r, out))\n        return false;"
        return self.t(
            C_LIST, s=st.name, S=st.schema_name, next_read=next_read,
            list_write=self.sig(f"static {p}_status {s}_list_write",
                           [f"struct {p}_wr *w", f"const struct {s}_list *in"], " {"),
            list_size=self.sig(f"static size_t {s}_list_size", [f"const struct {s}_list *in"], " {"),
            iter_init=self.sig(f"void {s}_iter_init",
                          [f"struct {s}_iter *it", f"const struct {s}_list *list"], " {"),
            iter_next=self.sig(f"bool {s}_iter_next", [f"struct {s}_iter *it", f"struct {s} *out"], " {"))

    def c_message(self, st: StructDecl) -> str:
        p, P, s = self.p, self.P, f"{self.p}_{st.name}"
        encode_max = ""
        if st.max_declared:
            m = f"{P}_{st.name.upper()}_MAX_SIZE"
            encode_max = f"    if ({s}_size(in) > {m})\n        return {P}_INVALID;\n"
        if st.name in self.core:
            decode_body = "\n".join([f"    struct {s}_core core;",
                                     f"    {p}_status st = {s}_core_decode(&core, buf, len);",
                                     f"    if (st == {P}_OK)",
                                     f"        {s}_view(buf, &core, out);",
                                     "    return st;"])
        else:
            decode_body = f"    return {s}_core_decode(out, buf, len);"
        return self.t(
            C_MESSAGE, s=s, encode_max=encode_max, decode_body=decode_body,
            decode=self.sig(f"{p}_status {s}_decode",
                       [f"struct {s} *out", "const uint8_t *buf", "size_t len"], " {"),
            encode=self.sig(f"{p}_status {s}_encode",
                       [f"const struct {s} *in", "uint8_t *buf", "size_t cap",
                        "size_t *written"], " {"),
            encoded_size=self.sig(f"size_t {s}_encoded_size", [f"const struct {s} *in"], " {"))

class FuzzEmitter(Emitter):
    """A libFuzzer harness for the generated code (<proto>_fuzz.c).

    Each input is used twice. As a packet: decode it, touch every view, and
    re-encode it. As a recipe: build_<struct> functions read choices (tags,
    list counts, lengths, values) from it to build a valid message, which
    must encode, decode and re-encode identically. The second half reaches
    deep structure (options, odd lengths, every arm) that random bytes
    rarely decode to, because the encoder computes lengths and padding.
    """

    def harness(self) -> str:
        ops = [op for st in self.proto.structs for op in st.ops]
        self.uses_arena = any(isinstance(op, (Cstr, List)) for op in ops)
        base = self.proto.base.structs if self.proto.base else []
        self.structs = {st.name: st for st in [*base, *self.proto.structs]}
        self.enums = {e.name: e for e in [*(self.proto.base.enums if self.proto.base else []),
                                           *self.proto.enums]}
        for name, variants in self.proto.added.items():
            e = self.enums[name]
            self.enums[name] = EnumDecl(e.name, e.decl, e.width, e.variants + variants)
        # the base's walk and build functions are its harness's own
        needed, todo = [], [st for st in self.proto.structs]
        while todo:
            for op in todo.pop().ops:
                for name in ([op.struct] if isinstance(op, Sub) else
                             [a.struct for a in op.arms] if isinstance(op, Dispatch) else []):
                    st = self.structs[name]
                    if st in base and st not in needed:
                        needed.append(st)
                        todo.append(st)
        fuzzed = [st for st in base if st in needed] + self.proto.structs
        out = [f"/* Generated from {self.proto.source} -- do not edit.",
               " *",
               f" * libFuzzer harness for the code in {self.c_file}. Each input is used twice:",
               " * as a packet to decode (decode_<message>), and as a recipe for building",
               " * a valid message to encode (encode_<message>).",
               " *",
               " *   clang -std=c23 -g -fsanitize=fuzzer,address,undefined \\",
               f" *       {self.fuzz_file} {self.c_file} -o {self.fuzz_file.removesuffix('.c')}",
               " */",
               "#include <stdlib.h>", "#include <string.h>", "",
               f'#include "{self.h_file}"', "",
               self.t(F_COMMON)]
        body = []
        for st in fuzzed:
            body += self.walk(st)
        for st in fuzzed:
            body += self.build(st)
        for st in self.proto.structs:
            if st.is_message:
                body += self.decode_message(st, self.exact(st))
                body += self.encode_message(st)
        out += [self.helpers("\n".join(body)), *body]
        out += ["int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {",
                "    /* An exact-size heap copy, so ASan catches any overread. */",
                "    uint8_t *buf = malloc(size != 0 ? size : 1);",
                "    if (size != 0)",
                "        memcpy(buf, data, size);"]
        for st in self.proto.structs:
            if st.is_message:
                out += [f"    decode_{st.name}(buf, size);",
                        f"    encode_{st.name}(buf, size);"]
        out += ["    free(buf);", "    return 0;", "}"]
        return "\n".join(out) + "\n"

    def helpers(self, body: str) -> str:
        """Every F_HELPERS entry the harness calls, directly or indirectly."""
        texts = {k: self.t(v) for k, v in F_HELPERS}
        used, changed = set(), True
        while changed:
            search = body + "".join(texts[k] for k in used)
            new = {k for k in texts if k not in used and f"{k}(" in search}
            used |= new
            changed = bool(new)
        return "\n".join(texts[k] for k, _ in F_HELPERS if k in used)

    # ---- decode side -------------------------------------------------------

    def walk(self, st: StructDecl) -> list[str]:
        """Touch every view and list element of a decoded struct."""
        p, P = self.p, self.P
        body = []
        for op in st.ops:
            match op:
                case Cstr():
                    body.append(f"    walk_cstr(&v->{op.field});")
                case Rest() | Bytes():
                    body.append(f"    walk_bytes(&v->{op.field});")
                case Sub():
                    body.append(f"    walk_{op.struct}(&v->{op.field});")
                case List():
                    e = f"{p}_{op.elem}"
                    body += ["    {",
                             f"        struct {e}_iter it;",
                             f"        struct {e} item;",
                             f"        {e}_iter_init(&it, &v->{op.field});",
                             f"        while ({e}_iter_next(&it, &item))",
                             f"            walk_{op.elem}(&item);",
                             "    }"]
                case Dispatch():
                    body.append(f"    switch ({self.tag(op, f'v->{op.tag}')}) {{")
                    for a in op.arms:
                        body += [f"    case {self.econst(op.enum, t)}:" for t in a.tags]
                        body += [f"        walk_{a.struct}(&v->{op.field}.{a.member});",
                                 "        break;"]
                    body.append("    default:")
                    if op.fallback:
                        body.append(f"        walk_bytes(&v->{op.field}.unknown);")
                    body += ["        break;", "    }"]
        return [self.sig(f"static void walk_{st.name}",
                         [f"const struct {self.sname(st.name)} *v"], " {"),
                *(body or ["    (void)v;"]), "}", ""]

    def exact(self, st: StructDecl) -> bool:
        """True if decode -> encode reproduces the input byte for byte: no
        reserved field or padding is reachable from st, except inside lists,
        which encode copies from their raw bytes."""
        seen = set()
        def ok(s: StructDecl) -> bool:
            if s.name in seen:
                return True
            seen.add(s.name)
            for op in s.ops:
                match op:
                    case Fixed(field=None):
                        return False
                    case Bytes() if op.pad > 1:
                        return False
                    case Group() if any(b.field is None and b.const is None and
                                        b.length_of is None for b in op.bits):
                        return False
                    case Sub() if not ok(self.structs[op.struct]):
                        return False
                    case Dispatch() if not all(ok(self.structs[a.struct]) for a in op.arms):
                        return False
            return True
        return ok(st)

    def encoded(self, msg: str, buf: str, more: list[str] = ()) -> str:
        """The test that encoding msg into buf succeeds with size bytes,
        and the further tests in more."""
        return self.join_wrapped("    if (", [f"{self.m}_encode(&{msg}, {buf}, size, &n) != "
                                            f"{self.P}_OK", "n != size", *more], " || ", ")")

    def decode_message(self, st: StructDecl, exact: bool) -> list[str]:
        p, P, m = self.p, self.P, f"{self.p}_{st.name}"
        self.m = m
        if exact:
            comment = ["/* Decode then encode must give back the input exactly. */"]
            check = ["    if (memcmp(a, buf, size) != 0)",
                     "        abort();"]
        else:
            comment = [f"/* {st.schema_name} has reserved fields or padding, which decode "
                       "ignores and",
                       " * encode writes as zeros, so the first encode may differ from the",
                       " * input there. It must still have the same length, decode again, and",
                       " * encode to identical bytes. */"]
            check = [f"    struct {m} again;",
                     f"    if ({m}_decode(&again, a, size) != {P}_OK)",
                     "        abort();",
                     self.encoded("again", "b", ["memcmp(a, b, size) != 0"]),
                     "        abort();"]
        return [*comment,
                f"static void decode_{st.name}(const uint8_t *buf, size_t size) {{",
                f"    struct {m} msg;",
                f"    if ({m}_decode(&msg, buf, size) != {P}_OK)",
                "        return;",
                f"    walk_{st.name}(&msg);",
                f"    if ({m}_encoded_size(&msg) != size)",
                "        abort();",
                "    uint8_t *a = malloc(size != 0 ? size : 1);",
                "    uint8_t *b = malloc(size != 0 ? size : 1);",
                "    size_t n = 0;",
                self.encoded("msg", "a"),
                "        abort();",
                "    if (size != 0 &&",
                f"        {m}_encode(&msg, b, size - 1, &n) != {P}_NOSPACE)",
                "        abort();",
                *check,
                "    free(a);",
                "    free(b);",
                "}", ""]

    # ---- encode side -------------------------------------------------------

    def build(self, st: StructDecl) -> list[str]:
        """Fill a struct with valid values chosen by the input."""
        p, P = self.p, self.P
        body = []
        for op in st.ops:
            match op:
                case Group():
                    for b in op.bits:
                        mask = hex((1 << b.width) - 1)
                        if b.signed:  # -2^(w-1) .. 2^(w-1) - 1
                            body.append(f"    v->{b.field} = ({self.member_type(b)})"
                                        f"((int64_t)(take_u32(in) & {mask}) - "
                                        f"{1 << (b.width - 1)});")
                        elif b.field is not None:
                            body.append(f"    v->{b.field} = ({self.member_type(b)})"
                                        f"(take_u32(in) & {mask});")
                case Fixed(field=None):
                    pass
                case Fixed(elem=1):
                    body.append(f"    take_raw(in, v->{op.field}, {op.count});")
                case Fixed():
                    body += [f"    for (size_t i = 0; i < {op.count}; i++)",
                             f"        v->{op.field}[i] = (uint{8 * op.elem}_t)take_u32(in);"]
                case Cstr():
                    body.append(f"    take_cstr(in, &v->{op.field});")
                case Rest():
                    body.append(f"    take_bytes(in, &v->{op.field}, SIZE_MAX);")
                case Bytes():
                    body.append(f"    take_bytes(in, &v->{op.field}, "
                                f"{hex((1 << op.len_width) - 1)});")
                case Sub():
                    body.append(f"    build_{op.struct}(in, &v->{op.field});")
                case List():
                    e = f"{p}_{op.elem}"
                    body += ["    {",
                             "        size_t n = take_u8(in) % 4;",
                             f"        struct {e} *items = arena_alloc(n * sizeof *items);",
                             "        if (items == NULL)",
                             "            n = 0;",
                             "        for (size_t i = 0; i < n; i++)",
                             f"            build_{op.elem}(in, &items[i]);",
                             f"        struct {e}_list list = {{ .items = items, .count = n }};",
                             f"        v->{op.field} = list;",
                             "    }"]
                case Dispatch():
                    body += self.build_dispatch(op)
        return [self.sig(f"static void build_{st.name}",
                         ["struct src *in", f"struct {self.sname(st.name)} *v"], " {"),
                *(body or ["    (void)in;", "    (void)v;"]), "}", ""]

    def build_dispatch(self, d: Dispatch) -> list[str]:
        enum = self.enums[d.enum]
        values = dict(enum.variants)
        cases = [(self.econst(d.enum, t), a) for a in d.arms for t in a.tags]
        unknown = None
        if d.fallback:  # a value no arm handles, if the enum's width has one
            listed = {values[t] for a in d.arms for t in a.tags}
            unknown = next((v for v in range(1 << enum.width) if v not in listed), None)
        n = len(cases) + (unknown is not None)
        lines = [f"    switch (take_u8(in) % {n}) {{"]
        for i, (tag, a) in enumerate(cases):
            lines += [f"    case {i}:",
                      f"        v->{d.tag} = {tag};",
                      f"        build_{a.struct}(in, &v->{d.field}.{a.member});",
                      "        break;"]
        if unknown is not None:
            lines += ["    default:",
                      f"        v->{d.tag} = (enum {self.ename(d.enum)}){unknown};  /* no arm */",
                      f"        take_bytes(in, &v->{d.field}.unknown, SIZE_MAX);",
                      "        break;"]
        else:  # the last case catches everything, so -Wswitch needs no default
            lines = [l if l != f"    case {len(cases) - 1}:" else "    default:" for l in lines]
        return lines + ["    }"]

    def encode_message(self, st: StructDecl) -> list[str]:
        p, P, m = self.p, self.P, f"{self.p}_{st.name}"
        self.m = m
        over_max = []
        if st.max_size is not None:  # a length field overflowed, or over a declared max
            over_max = [f"    if (size > {P}_{st.name.upper()}_MAX_SIZE) {{",
                        f"        if ({m}_encode(&msg, NULL, 0, &n) != {P}_INVALID)",
                        "            abort();",
                        "        return;",
                        "    }"]
        return [f"/* Build a valid {st.schema_name} from the input, then encode it: it must take",
                " * exactly encoded_size bytes, decode, and encode to identical bytes. */",
                f"static void encode_{st.name}(const uint8_t *data, size_t len) {{",
                "    struct src in = { data, data + len };",
                f"    struct {m} msg = {{}};",
                *(["    arena_used = 0;"] if self.uses_arena else []),
                f"    build_{st.name}(&in, &msg);",
                f"    size_t size = {m}_encoded_size(&msg);",
                "    size_t n = 0;",
                *over_max,
                "    uint8_t *a = malloc(size != 0 ? size : 1);",
                "    uint8_t *b = malloc(size != 0 ? size : 1);",
                self.encoded("msg", "a"),
                "        abort();",
                f"    struct {m} back;",
                f"    if ({m}_decode(&back, a, size) != {P}_OK)",
                "        abort();",
                self.encoded("back", "b", ["memcmp(a, b, size) != 0"]),
                "        abort();",
                "    free(a);",
                "    free(b);",
                "}", ""]


def emit(proto: Proto, name: str | None = None) -> tuple[str, str, str]:
    """(header, core header, source)."""
    e = Emitter(proto, name)
    body = e.source_body()
    core, used = e.core_header(body)
    return tuple(e.base_names(t) for t in (e.header(), core, e.source(body, used)))


def emit_fuzz(proto: Proto, name: str | None = None) -> str:
    e = FuzzEmitter(proto, name)
    return e.base_names(e.harness())


# ---- fuzz harness templates ------------------------------------------------------

F_COMMON = """\
/* Recipe input: choices are read from [p, end); past the end, they are 0. */
struct src {
    const uint8_t *p;
    const uint8_t *end;
};
"""

# Emitted in this order, each only if the harness calls it.
F_HELPERS = [
    ("take_u8", """\
static uint8_t take_u8(struct src *in) {
    return in->p < in->end ? *in->p++ : 0;
}
"""),
    ("take_u32", """\
static uint32_t take_u32(struct src *in) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++)
        v = v << 8 | take_u8(in);
    return v;
}
"""),
    ("take_raw", """\
static void take_raw(struct src *in, uint8_t *dst, size_t n) {
    for (size_t i = 0; i < n; i++)
        dst[i] = take_u8(in);
}
"""),
    ("arena_alloc", """\
/* Storage for list items and strings built from one recipe. */
static alignas(max_align_t) uint8_t arena[1 << 16];
static size_t arena_used;

static void *arena_alloc(size_t n) {
    size_t a = alignof(max_align_t);
    size_t at = (arena_used + a - 1) / a * a;
    if (n == 0 || n > sizeof arena - at)
        return NULL;
    arena_used = at + n;
    return arena + at;
}
"""),
    ("walk_bytes", """\
static volatile uint8_t sink;

static void walk_bytes(const struct ${p}_bytes *v) {
    if (v->len != 0)
        sink = v->ptr[v->len - 1];
}
"""),
    ("take_bytes", """\
/* A view into the recipe itself: up to max bytes, as many as remain. */
static void take_bytes(struct src *in, struct ${p}_bytes *v, size_t max) {
    size_t n = (size_t)take_u8(in) << 8 | take_u8(in);
    size_t left = (size_t)(in->end - in->p);
    n = n % (max < SIZE_MAX ? max + 1 : SIZE_MAX);
    v->len = n < left ? n : left;
    v->ptr = in->p;
    in->p += v->len;
}
"""),
    ("walk_cstr", """\
static void walk_cstr(const struct ${p}_cstr *v) {
    if (v->ptr[v->len] != '\\0')
        abort();
}
"""),
    ("take_cstr", """\
/* A short string without NULs, copied into the arena. */
static void take_cstr(struct src *in, struct ${p}_cstr *v) {
    size_t n = take_u8(in) % 16;
    char *s = arena_alloc(n + 1);
    if (s == NULL)
        n = 0, s = "";
    for (size_t i = 0; i < n; i++) {
        uint8_t c = take_u8(in);
        s[i] = (char)(c != 0 ? c : 'x');
    }
    v->ptr = s;
    v->len = n;
}
"""),
]


# ---- templates ----------------------------------------------------------------
# $p/$P: prefix in lower/upper case; $s/$S: list element (C/schema name).
# Function signatures that depend on name lengths are passed in pre-wrapped.

H_STATUS = """\
typedef enum {
    ${P}_OK = 0,
    /* decode: malformed or truncated input;
     * encode: unencodable input (unknown tag, value too wide for its field,
     *         NUL in cstr, message over its declared maximum size) */
    ${P}_INVALID,
    /* encode: output buffer too small */
    ${P}_NOSPACE,
} ${p}_status;
"""

H_CSTR = r"""/* cstr: points into the buffer. After a successful decode, ptr[len] == '\0',
 * so ptr is also usable as a C string. len excludes the terminator. */
struct ${p}_cstr {
    const char *ptr;
    size_t len;
};
"""

H_BYTES = """\
/* u8[..] and u8[len]: points into the buffer. */
struct ${p}_bytes {
    const uint8_t *ptr;
    size_t len;
};
"""

H_LIST = """\
/* ${S}[..]
 * decode: raw/raw_len cover the validated wire bytes; walk them with
 *         ${p}_${s}_iter. items is NULL.
 * encode: if items is non-NULL, the count entries are written;
 *         otherwise raw is copied as-is (so decode -> encode round-trips). */
struct ${p}_${s}_list {
    const uint8_t *raw;
    size_t raw_len;
    const struct ${p}_${s} *items;
    size_t count;
};

struct ${p}_${s}_iter {
    const uint8_t *pos;
    const uint8_t *end;
};
"""

H_CSTR_MACRO = """\
/* Initializer for a cstr from a string literal (encode side). */
#define ${P}_CSTR(s) { .ptr = (s), .len = sizeof(s) - 1 }
"""

H_CORE_MACROS = """\
#ifdef __bpf__
#ifndef ${P}_CAP
#define ${P}_CAP 2048
#endif
static_assert((${P}_CAP & (${P}_CAP - 1)) == 0,
              "${P}_CAP must be a power of two");
#ifndef ${P}_LIST_MAX
#define ${P}_LIST_MAX 32
#endif
#define ${P}_INLINE static inline __attribute__((always_inline))
#define ${P}_AT(off) ((off) & (${P}_CAP - 1))
/* Whether *n is nonzero. The empty asm hides *n from the compiler, which
 * could otherwise prove the loop ends on its own and drop the count, leaving
 * the verifier a loop it cannot bound. It is libbpf's barrier_var(). */
${P}_INLINE bool ${p}_more(size_t *n) {
    __asm__ volatile("" : "+r"(*n));
    return *n != 0;
}

#define ${P}_REPEAT(n) \\
    for (size_t ${p}_n_ = (n) < ${P}_LIST_MAX ? (n) : ${P}_LIST_MAX; \\
         ${p}_more(&${p}_n_); ${p}_n_--)
#else
#include <string.h>

#define ${P}_INLINE static inline
#define ${P}_AT(off) (off)
#define ${P}_REPEAT(n) \\
    for (size_t ${p}_n_ = (n); ${p}_n_ != 0; ${p}_n_--)
#endif
"""

C_RD_CURSOR = """\
/* Read cursor over buf[off, end). Every read checks bounds first. */
struct ${p}_rd {
    const uint8_t *buf;
    size_t off;
    size_t end;
};
"""

C_WR_CURSOR = """\
/* Write cursor over buf[off, end). Every write checks bounds first. */
struct ${p}_wr {
    uint8_t *buf;
    size_t off;
    size_t end;
};
"""

C_MARK = """\
/* A field being written in place, between its _begin and _end: its contents
 * start at start, and its length, if it has one, goes at length_at. */
struct ${p}_mark {
    size_t start;
    size_t length_at;
};
"""

C_SPAN = """\
/* A view decoded from buf, as an offset into it and a length. */
struct ${p}_span {
    size_t off;
    size_t len;
};
"""

# Emitted in this order, each only if the generated code calls it.
PRIMITIVES = [
    ("rd_left", """\
${P}_INLINE size_t ${p}_rd_left(const struct ${p}_rd *r) {
    return r->end - r->off;
}
"""),
    ("rd_at", """\
/* The byte i past the cursor; callers check bounds first. */
${P}_INLINE uint8_t ${p}_rd_at(const struct ${p}_rd *r, size_t i) {
    return r->buf[${P}_AT(r->off + i)];
}
"""),
    ("rd_u8", """\
${P}_INLINE bool ${p}_rd_u8(struct ${p}_rd *r, uint8_t *v) {
    if (${p}_rd_left(r) < 1)
        return false;
    *v = ${p}_rd_at(r, 0);
    r->off += 1;
    return true;
}
"""),
    ("rd_u16", """\
${P}_INLINE bool ${p}_rd_u16(struct ${p}_rd *r, uint16_t *v) {
    if (${p}_rd_left(r) < 2)
        return false;
    *v = (uint16_t)((uint16_t)${p}_rd_at(r, 0) << 8 | ${p}_rd_at(r, 1));
    r->off += 2;
    return true;
}
"""),
    ("rd_u24", """\
${P}_INLINE bool ${p}_rd_u24(struct ${p}_rd *r, uint32_t *v) {
    if (${p}_rd_left(r) < 3)
        return false;
    *v = (uint32_t)${p}_rd_at(r, 0) << 16 | (uint32_t)${p}_rd_at(r, 1) << 8
       | ${p}_rd_at(r, 2);
    r->off += 3;
    return true;
}
"""),
    ("rd_u32", """\
${P}_INLINE bool ${p}_rd_u32(struct ${p}_rd *r, uint32_t *v) {
    if (${p}_rd_left(r) < 4)
        return false;
    *v = (uint32_t)${p}_rd_at(r, 0) << 24 | (uint32_t)${p}_rd_at(r, 1) << 16
       | (uint32_t)${p}_rd_at(r, 2) << 8 | ${p}_rd_at(r, 3);
    r->off += 4;
    return true;
}
"""),
    ("rd_skip", """\
${P}_INLINE bool ${p}_rd_skip(struct ${p}_rd *r, size_t n) {
    if (${p}_rd_left(r) < n)
        return false;
    r->off += n;
    return true;
}
"""),
    ("rd_raw", """\
${P}_INLINE bool ${p}_rd_raw(struct ${p}_rd *r, uint8_t *dst, size_t n) {
    if (${p}_rd_left(r) < n)
        return false;
    for (size_t i = 0; i < n; i++)
        dst[i] = ${p}_rd_at(r, i);
    r->off += n;
    return true;
}
"""),
    ("rd_cstr", """\
${P}_INLINE bool ${p}_rd_cstr(struct ${p}_rd *r, struct ${p}_span *v) {
    for (size_t i = 0; i < ${p}_rd_left(r); i++) {
        if (${p}_rd_at(r, i) == 0) {
            v->off = r->off;
            v->len = i;
            r->off += i + 1;
            return true;
        }
    }
    return false;
}
"""),
    ("rd_sub", """\
/* Splits the next n bytes off r into sub. */
${P}_INLINE bool ${p}_rd_sub(struct ${p}_rd *r, struct ${p}_rd *sub,
                           size_t n) {
    if (${p}_rd_left(r) < n)
        return false;
    sub->buf = r->buf;
    sub->off = r->off;
    sub->end = r->off + n;
    r->off += n;
    return true;
}
"""),
    ("rd_rest", """\
${P}_INLINE bool ${p}_rd_rest(struct ${p}_rd *r, struct ${p}_span *v) {
    v->off = r->off;
    v->len = ${p}_rd_left(r);
    r->off = r->end;
    return true;
}
"""),
    ("rd_bytes", """\
${P}_INLINE bool ${p}_rd_bytes(struct ${p}_rd *r, struct ${p}_span *v,
                             size_t n) {
    if (${p}_rd_left(r) < n)
        return false;
    v->off = r->off;
    v->len = n;
    r->off += n;
    return true;
}
"""),
    ("ptr", """\
/* base + off, without adding to a null base. */
static const uint8_t *${p}_ptr(const uint8_t *base, size_t off) {
    return off != 0 ? base + off : base;
}
"""),
    ("wr_left", """\
${P}_INLINE size_t ${p}_wr_left(const struct ${p}_wr *w) {
    return w->end - w->off;
}
"""),
    ("wr_at", """\
/* Where the byte i past the cursor goes; callers check bounds first. Writers
 * take the buffer and offset into locals first: a byte store could alias the
 * cursor, which would make the compiler reload it after every byte. */
${P}_INLINE uint8_t *${p}_wr_at(uint8_t *buf, size_t off, size_t i) {
    return &buf[${P}_AT(off + i)];
}
"""),
    ("wr_u8", """\
${P}_INLINE ${p}_status ${p}_wr_u8(struct ${p}_wr *w, uint8_t v) {
    if (${p}_wr_left(w) < 1)
        return ${P}_NOSPACE;
    *${p}_wr_at(w->buf, w->off, 0) = v;
    w->off += 1;
    return ${P}_OK;
}
"""),
    ("wr_u16", """\
${P}_INLINE ${p}_status ${p}_wr_u16(struct ${p}_wr *w, uint16_t v) {
    if (${p}_wr_left(w) < 2)
        return ${P}_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *${p}_wr_at(buf, off, 0) = (uint8_t)(v >> 8);
    *${p}_wr_at(buf, off, 1) = (uint8_t)v;
    w->off = off + 2;
    return ${P}_OK;
}
"""),
    ("wr_u24", """\
${P}_INLINE ${p}_status ${p}_wr_u24(struct ${p}_wr *w, uint32_t v) {
    if (${p}_wr_left(w) < 3)
        return ${P}_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *${p}_wr_at(buf, off, 0) = (uint8_t)(v >> 16);
    *${p}_wr_at(buf, off, 1) = (uint8_t)(v >> 8);
    *${p}_wr_at(buf, off, 2) = (uint8_t)v;
    w->off = off + 3;
    return ${P}_OK;
}
"""),
    ("wr_u32", """\
${P}_INLINE ${p}_status ${p}_wr_u32(struct ${p}_wr *w, uint32_t v) {
    if (${p}_wr_left(w) < 4)
        return ${P}_NOSPACE;
    uint8_t *buf = w->buf;
    size_t off = w->off;
    *${p}_wr_at(buf, off, 0) = (uint8_t)(v >> 24);
    *${p}_wr_at(buf, off, 1) = (uint8_t)(v >> 16);
    *${p}_wr_at(buf, off, 2) = (uint8_t)(v >> 8);
    *${p}_wr_at(buf, off, 3) = (uint8_t)v;
    w->off = off + 4;
    return ${P}_OK;
}
"""),
    ("wr_raw", """\
${P}_INLINE ${p}_status ${p}_wr_raw(struct ${p}_wr *w,
                                  const void *restrict src, size_t n) {
    if (${p}_wr_left(w) < n)
        return ${P}_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *${p}_wr_at(buf, off, i) = ((const uint8_t *)src)[i];
#else
    if (n != 0)
        memcpy(w->buf + w->off, src, n);
#endif
    w->off += n;
    return ${P}_OK;
}
"""),
    ("wr_zero", """\
${P}_INLINE ${p}_status ${p}_wr_zero(struct ${p}_wr *w, size_t n) {
    if (${p}_wr_left(w) < n)
        return ${P}_NOSPACE;
#ifdef __bpf__
    uint8_t *buf = w->buf;
    size_t off = w->off;
    for (size_t i = 0; i < n; i++)
        *${p}_wr_at(buf, off, i) = 0;
#else
    if (n != 0)
        memset(w->buf + w->off, 0, n);
#endif
    w->off += n;
    return ${P}_OK;
}
"""),
    ("wr_or", """\
/* ORs v into the n bytes at at, big-endian: fills in a length field that
 * shares its bytes with other fields and was written as zero. gcc encodes
 * measurably slower with it than with wr_put. */
${P}_INLINE void ${p}_wr_or(struct ${p}_wr *w, size_t at, uint32_t v,
                          size_t n) {
    uint8_t *buf = w->buf;
    for (size_t i = 0; i < n; i++)
        *${p}_wr_at(buf, at, i) |= (uint8_t)(v >> 8 * (n - 1 - i));
}
"""),
    ("wr_put", """\
/* Sets the n bytes at at to v, big-endian: fills in a length field that was
 * written as zero. */
${P}_INLINE void ${p}_wr_put(struct ${p}_wr *w, size_t at, uint32_t v,
                           size_t n) {
    uint8_t *buf = w->buf;
    for (size_t i = 0; i < n; i++)
        *${p}_wr_at(buf, at, i) = (uint8_t)(v >> 8 * (n - 1 - i));
}
"""),
    ("wr_nul", """\
/* Ends a cstr written from start: it must hold no NUL of its own. */
${P}_INLINE ${p}_status ${p}_wr_nul(struct ${p}_wr *w, size_t start) {
#ifdef __bpf__
    for (size_t i = start; i < w->off; i++)
        if (*${p}_wr_at(w->buf, i, 0) == 0)
            return ${P}_INVALID;
#else
    if (memchr(w->buf + start, 0, w->off - start) != NULL)
        return ${P}_INVALID;
#endif
    return ${p}_wr_u8(w, 0);
}
"""),
    ("cstr_size", """\
${P}_INLINE size_t ${p}_cstr_size(const struct ${p}_cstr *v) {
    return v->len + 1;
}
"""),
    ("sext", """\
/* The low `bits` bits of v as a two's complement integer. */
${P}_INLINE int32_t ${p}_sext(uint32_t v, unsigned bits) {
    uint32_t sign = (uint32_t)1 << (bits - 1);
    uint32_t mask = sign * 2 - 1;  /* wraps to all ones for 32 bits */
    return (v & sign) != 0 ? -(int32_t)(~v & mask) - 1 : (int32_t)(v & mask);
}
"""),
    ("pad_len", """\
/* Zero bytes that pad n bytes to a multiple of align. */
${P}_INLINE size_t ${p}_pad_len(size_t n, size_t align) {
    return (align - n % align) % align;
}
"""),
    ("CHECK", """\
#define ${P}_CHECK(cond) \\
    do { \\
        if (!(cond)) \\
            return false; \\
    } while (0)
"""),
    ("TRY", """\
#define ${P}_TRY(expr) \\
    do { \\
        ${p}_status st_ = (expr); \\
        if (st_ != ${P}_OK) \\
            return st_; \\
    } while (0)
"""),
]

C_LIST_READ = """\
/* Consumes the rest of r. Fails unless it is a whole number of ${S}s. */
${list_read}
    size_t start = r->off;
    struct ${elem} tmp;
    /* Each ${S} takes at least ${min} bytes, which bounds the loop. */
    ${P}_REPEAT(${left}) {
        if (r->off == r->end)
            break;
        ${P}_CHECK(${p}_${s}_read(r, &tmp));
    }
    out->off = start;
    out->len = r->off - start;
    return r->off == r->end;
}
"""

C_LIST = """\
${list_write}
    if (in->items != NULL) {
        for (size_t i = 0; i < in->count; i++)
            ${P}_TRY(${p}_${s}_write(w, &in->items[i]));
        return ${P}_OK;
    }
    if (in->raw_len == 0)
        return ${P}_OK;
    /* raw may have been filled in by hand: encode never emits bytes that
     * decode would reject. */
    struct ${p}_rd r = { in->raw, 0, in->raw_len };
    struct ${p}_span check;
    if (!${p}_${s}_list_read(&r, &check))
        return ${P}_INVALID;
    return ${p}_wr_raw(w, in->raw, in->raw_len);
}

${list_size}
    if (in->items == NULL)
        return in->raw_len;
    size_t n = 0;
    for (size_t i = 0; i < in->count; i++)
        n += ${p}_${s}_size(&in->items[i]);
    return n;
}

${iter_init}
    it->pos = list->raw;
    it->end = list->raw_len != 0 ? list->raw + list->raw_len : list->raw;
}

${iter_next}
    if (it->pos == it->end)
        return false;
    struct ${p}_rd r = { it->pos, 0, (size_t)(it->end - it->pos) };
${next_read}
    it->pos += r.off;
    return true;
}
"""

C_CORE_DECODE = """\
/* Decode one ${S}; views in *out are offsets into buf. */
${decode}
${decode_max}#ifdef __bpf__
    if (len > ${P}_CAP)
        return ${P}_INVALID;
#endif
    struct ${p}_rd r = { buf, 0, len };
    /* The message must account for every byte of the input. */
    if (!${s}_read(&r, out) || r.off != r.end)
        return ${P}_INVALID;
    return ${P}_OK;
}
"""

C_MESSAGE = """\
${decode}
${decode_body}
}

${encode}
${encode_max}    struct ${p}_wr w = { buf, 0, cap };
    ${P}_TRY(${s}_write(&w, in));
    *written = w.off;
    return ${P}_OK;
}

${encoded_size}
    return ${s}_size(in);
}
"""
