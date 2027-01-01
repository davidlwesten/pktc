"""pktc: schema -> <proto>_gen.h, <proto>_core.h, <proto>_gen.c (+ <proto>_fuzz.c).

    python3 pktc.py SCHEMA [-I DIR]... [-o OUTDIR] [--name NAME] [--fuzz]
    python3 pktc.py --version

A schema that starts with `extend "FILE";` finds FILE next to itself, then
in each -I DIR in order. OUTDIR defaults to the schema's directory. --name writes NAME.h, NAME_core.h
and NAME.c (and NAME_fuzz.c) instead; C names still come from the protocol. --fuzz also
writes a libFuzzer harness for the generated code.
"""
import argparse
import pathlib
import sys

from check import SchemaError, check
from emit import emit, emit_fuzz, file_names
from ir import lower
from schema import ParseError, parse

__version__ = "0.1.0"


def load(path: pathlib.Path, include: list[pathlib.Path] = ()):
    """Parse and check the schema at path, and the base it extends. An
    error carries the path of the file it is in."""
    try:
        s = parse(path.read_text())
        if s.extends is not None:
            found = next((d / s.extends for d in [path.parent, *include]
                          if (d / s.extends).is_file()), None)
            if found is None:
                raise SchemaError([(s.extends_line,
                                    f"cannot find base '{s.extends}'")])
            s.base = load(found, include)
            if s.base.extends is not None:
                raise SchemaError([(s.extends_line, f"'{s.extends}' extends another "
                                    "schema, which is not supported")])
        check(s)
    except (ParseError, SchemaError) as e:
        if not hasattr(e, "path"):
            e.path = path
        raise
    return s


def compile_schema(path: pathlib.Path, fuzz: bool = False,
                   name: str | None = None,
                   include: list[pathlib.Path] = ()) -> tuple[str, dict[str, str]]:
    """Return (proto name, {output file name: text})."""
    s = load(path, include)
    if s.base is not None:
        e = SchemaError([(s.extends_line, "extensions are checked but not generated yet")])
        e.path = path
        raise e
    proto = lower(s, path.name)
    h_file, core_file, c_file, fuzz_file = file_names(proto.name, name)
    h, core, c = emit(proto, name)
    files = {h_file: h, core_file: core, c_file: c}
    if fuzz:
        files[fuzz_file] = emit_fuzz(proto, name)
    return proto.name, files


def output_name(text: str) -> str:
    """--name: a bare file name without extension; -o picks the directory."""
    if not text or text in (".", "..") or "/" in text or "\\" in text:
        raise argparse.ArgumentTypeError(
            f"'{text}' is not a file name (use -o for the directory)")
    if text.endswith((".h", ".c")):
        raise argparse.ArgumentTypeError(
            f"'{text}' has an extension: pktc adds .h and .c")
    return text


def main() -> int:
    ap = argparse.ArgumentParser(prog="pktc", description="Generate C23 encode/decode code from a schema.")
    ap.add_argument("schema", type=pathlib.Path)
    ap.add_argument("-I", dest="include", action="append", default=[],
                    type=pathlib.Path, metavar="DIR",
                    help="also look for a base schema in DIR")
    ap.add_argument("-o", "--outdir", type=pathlib.Path)
    ap.add_argument("--name", type=output_name,
                    help="write NAME.h and NAME.c instead of <protocol>_gen.h "
                         "and <protocol>_gen.c")
    ap.add_argument("--fuzz", action="store_true", help="also write <proto>_fuzz.c")
    ap.add_argument("--version", action="version", version=f"pktc {__version__}")
    args = ap.parse_args()
    try:
        _, files = compile_schema(args.schema, args.fuzz, args.name, args.include)
    except ParseError as e:
        print(f"{e.path}:{e.line}:{e.column}: {e.msg}", file=sys.stderr)
        return 1
    except SchemaError as e:
        for line, msg in e.errors:
            print(f"{e.path}:{line}: {msg}", file=sys.stderr)
        return 1
    outdir = args.outdir or args.schema.parent
    for name, text in files.items():
        path = outdir / name
        path.write_text(text)
        print(f"wrote {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
