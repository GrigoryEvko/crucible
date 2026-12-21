"""loop derive vmlinux — write the vmlinux.h of the BPF programs for the BPF target of GCC, or compare it.

usage: loop derive vmlinux --write [--dump FILE]
       loop derive vmlinux --check

Header
    include/crucible/perf/bpf/vmlinux.h holds each type of the BTF of a
    kernel, as `bpftool btf dump file /sys/kernel/btf/vmlinux format c` writes
    it.  The BPF programs compile with the BPF target of GCC
    (cmake/CrucibleBpf.cmake), and GCC reads three parts of that dump in
    another way than clang:
      * The dump marks each record for CO-RE with `#pragma clang attribute
        push (__attribute__((preserve_access_index)), apply_to = record)`.
        GCC has no such pragma, so the write drops the pragma and its pop,
        and it puts the attribute on each record definition at the top of the
        file: `} __attribute__((preserve_access_index));`, or in the list of
        attributes of a packed record.  A field read of such a record then
        gets a CO-RE relocation, so the load moves the offset to the layout of
        the running kernel.  A record with no attribute bakes the offset of
        the kernel of the dump.
      * The dump declares the kfuncs of the kernel with clang attributes, such
        as address_space(1).  No program calls a kfunc, so the write drops the
        block of the kfunc prototypes.  A program that needs a kfunc declares
        it.
      * The dump declares `enum { false = 0, true = 1 }`, and C23 makes both
        names keywords.  The compile then takes -std=gnu17, and the write keeps
        the enumeration.
    The write puts the line HEAD_LINE first.  It is a fixed point: a write of
    the written header gives the same bytes.

Modes
    --write          write the header from the dump FILE, or from the header
                     itself with no --dump
    --check          compare the header with a write of itself, and write
                     nothing

Exit 0 when the header is written or agrees, 1 when it does not agree, 2 on a
usage error, 3 when the dump or the header cannot be read.
"""

import re
from pathlib import Path

from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT

PROGRAM = "loop derive vmlinux"
# The header, relative to the tree.
HEADER = Path("include") / "crucible" / "perf" / "bpf" / "vmlinux.h"
# The attribute of CO-RE that each record definition takes.
ATTRIBUTE = "preserve_access_index"
# The lines of the clang pragma of the dump, with their guard: the push after the head of the file and the pop
# before its end.
PRAGMA_PUSH = (
    "#ifndef BPF_NO_PRESERVE_ACCESS_INDEX",
    "#pragma clang attribute push (__attribute__((preserve_access_index)), apply_to = record)",
    "#endif",
)
PRAGMA_POP = ("#ifndef BPF_NO_PRESERVE_ACCESS_INDEX", "#pragma clang attribute pop", "#endif")
# The first line of the written header.  A dump has no such line, and the write puts it first.
HEAD_LINE = "/* `loop derive vmlinux` writes this header from a C dump of the BTF of a kernel. */"
# The first line of the block of the kfunc prototypes.  Its #endif is the first line "#endif" after it.
KFUNC_START = "#ifndef BPF_NO_KFUNC_PROTOTYPES"
# The first line of a record definition at the top of the file: a struct or a union, with a name or under a
# typedef.  The body of a record is indented, so the end of the definition is the next line that starts with }.
RECORD_START = re.compile(r"^(typedef )?(struct|union)( [A-Za-z_0-9]+)? \{$")
# The end of a record definition: the attributes of the record, if any, and the name of a typedef, if any.
RECORD_END = re.compile(r"^\}( __attribute__\(\((?P<attributes>.*)\)\))?(?P<name> [A-Za-z_0-9]+)?;$")


class HeaderError(Exception):
    """The dump holds a form of a record that the write cannot mark."""


def marked_end(line: str) -> str:
    """Return the end of a record definition with the attribute ATTRIBUTE in its list of attributes.

    Raises:
        HeaderError: If the line is no end of a record definition
    """
    found = RECORD_END.match(line)
    if found is None:
        raise HeaderError(f"the end of a record definition has a form that the write does not know: {line!r}")
    attributes = [item.strip() for item in (found["attributes"] or "").split(",") if item.strip()]
    if ATTRIBUTE not in attributes:
        attributes.append(ATTRIBUTE)
    return f"}} __attribute__(({', '.join(attributes)})){found['name'] or ''};"


def without_block(lines: list[str], block: tuple[str, ...]) -> list[str]:
    """Return the lines with each run of lines that is the block removed.  Complexity: linear in the lines."""
    kept: list[str] = []
    index = 0
    while index < len(lines):
        if tuple(lines[index : index + len(block)]) == block:
            index += len(block)
            continue
        kept.append(lines[index])
        index += 1
    return kept


def without_kfuncs(lines: list[str]) -> list[str]:
    """Return the lines with the block of the kfunc prototypes removed: KFUNC_START up to its #endif."""
    if KFUNC_START not in lines:
        return lines
    start = lines.index(KFUNC_START)
    end = lines.index("#endif", start)
    return lines[:start] + lines[end + 1 :]


def written(dump: str) -> str:
    """Return the header for the BPF target of GCC from a C dump of a BTF (the header).

    Complexity: linear in the lines of the dump.

    Raises:
        HeaderError: If a record definition has an end of a form that the write does not know
    """
    lines = without_kfuncs(without_block(without_block(dump.split("\n"), PRAGMA_PUSH), PRAGMA_POP))
    if lines[0] != HEAD_LINE:
        lines.insert(0, HEAD_LINE)
    marked: list[str] = []
    is_in_record = False
    for line in lines:
        if is_in_record and line.startswith("}"):
            marked.append(marked_end(line))
            is_in_record = False
            continue
        if RECORD_START.match(line):
            is_in_record = True
        marked.append(line)
    return "\n".join(marked)


def main(argv: list[str]) -> int:
    """Run one mode (the modes).

    Args:
        argv: The words after `loop derive vmlinux`

    Returns:
        The exit code
    """
    from assay.core import cli

    parser = cli.parser(PROGRAM, "write the vmlinux.h of the BPF programs for the BPF target of GCC")
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--write", action="store_true", help="write the header from the dump, or from itself")
    modes.add_argument("--check", action="store_true", help="compare the header with a write of itself")
    parser.add_argument("--dump", metavar="FILE", default=None, help="the C dump of the BTF, for --write")
    try:
        options = parser.parse_args(argv)
    except SystemExit as stop:
        return ExitCode.OK if stop.code == 0 else ExitCode.USAGE
    if options.check and options.dump is not None:
        check_report.write_line(f"{PROGRAM}: --dump goes only with --write", is_error=True)
        return ExitCode.USAGE
    header = REPO_ROOT / HEADER
    source = Path(options.dump) if options.dump is not None else header
    try:
        text = source.read_text(encoding="utf-8")
        result = written(text)
    except OSError as problem:
        check_report.write_line(f"{PROGRAM}: {source} cannot be read: {problem}", is_error=True)
        return ExitCode.MISSING_INPUT
    except HeaderError as problem:
        check_report.write_line(f"{PROGRAM}: {source}: {problem}", is_error=True)
        return ExitCode.MISSING_INPUT
    if options.check:
        if result == text:
            return ExitCode.OK
        check_report.write_line(
            f"{PROGRAM}: {HEADER} is not what `{PROGRAM} --write` writes.  Run that write", is_error=True
        )
        return ExitCode.FINDINGS
    header.write_text(result, encoding="utf-8")
    check_report.write_line(f"{PROGRAM}: wrote {HEADER}")
    return ExitCode.OK
