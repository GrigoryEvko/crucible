"""The test of the writer of vmlinux.h for the BPF target of GCC (assay.loop.derive.vmlinux).

`guard selftest tests.loop.derive.test_vmlinux` runs the test.  The cases hold:
  * The end of each form of a record definition takes the attribute of CO-RE: a
    plain end, a packed end, the end of a typedef and an end that has the
    attribute.  An end of another form is refused
  * A write of a planted dump drops the clang pragma, its pop and the kfunc
    prototypes, puts the head line first, marks each record and no enumeration,
    and is a fixed point
  * The header of the tree is a fixed point of the write
  * The command line of main.
Exit 0 when each case holds, else 1.
"""

import functools

from assay.core import testing
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT
from assay.loop.derive import vmlinux

# A planted dump with each part that the write changes.
DUMP = "\n".join(
    [
        "#ifndef __VMLINUX_H__",
        "#define __VMLINUX_H__",
        "",
        *vmlinux.PRAGMA_PUSH,
        "",
        "struct task_struct {",
        "\tint pid;",
        "\tstruct {",
        "\t\tint inner;",
        "\t} nested;",
        "};",
        "",
        "struct packed_record {",
        "\tchar byte;",
        "} __attribute__((packed));",
        "",
        "typedef struct {",
        "\tint word;",
        "} named_t;",
        "",
        "enum {",
        "\tfalse = 0,",
        "\ttrue = 1,",
        "};",
        "",
        vmlinux.KFUNC_START,
        "extern void __attribute__((address_space(1))) *bpf_arena_alloc_pages(void) __weak __ksym;",
        "#endif",
        "",
        *vmlinux.PRAGMA_POP,
        "",
        "#endif /* __VMLINUX_H__ */",
        "",
    ]
)


def end_cases(expect: testing.Expect) -> None:
    """Hold the end of each form of a record definition, and the refusal of another form."""
    expect("a plain end takes the attribute", vmlinux.marked_end("};") == "} __attribute__((preserve_access_index));")
    expect(
        "a packed end takes the attribute in its list",
        vmlinux.marked_end("} __attribute__((packed));") == "} __attribute__((packed, preserve_access_index));",
    )
    expect(
        "the end of a typedef keeps its name after the attribute",
        vmlinux.marked_end("} named_t;") == "} __attribute__((preserve_access_index)) named_t;",
    )
    expect(
        "an end with the attribute stays as it is",
        vmlinux.marked_end("} __attribute__((preserve_access_index));") == "} __attribute__((preserve_access_index));",
    )
    try:
        vmlinux.marked_end("} *pointer_t;")
        refused = False
    except vmlinux.HeaderError:
        refused = True
    expect("an end of another form is refused", refused)


def write_cases(expect: testing.Expect) -> None:
    """Hold the write of the planted dump and its fixed point."""
    result = vmlinux.written(DUMP)
    lines = result.split("\n")
    expect("the write puts the head line first", lines[0] == vmlinux.HEAD_LINE)
    expect("the write drops the clang pragma and its pop", "pragma clang" not in result)
    expect("the write drops the kfunc prototypes", "address_space" not in result and vmlinux.KFUNC_START not in result)
    expect(
        "the write marks each of the three records",
        lines.count("} __attribute__((preserve_access_index));") == 1
        and "} __attribute__((packed, preserve_access_index));" in lines
        and "} __attribute__((preserve_access_index)) named_t;" in lines,
    )
    expect("the write marks no nested record and no enumeration", "\t} nested;" in lines and lines.count("};") == 1)
    expect("the write is a fixed point", vmlinux.written(result) == result)


def tree_cases(expect: testing.Expect) -> None:
    """Hold the header of the tree as a fixed point of the write."""
    text = (REPO_ROOT / vmlinux.HEADER).read_text(encoding="utf-8")
    expect("the header of the tree is what the write writes", vmlinux.written(text) == text)


# The command lines that main refuses as usage errors.
USAGE_WORDS = ((), ("--write", "--check"), ("--check", "--dump", "dump.h"), ("--unknown",))


def command_cases(expect: testing.Expect) -> None:
    """Hold the usage errors of main (USAGE_WORDS), a missing dump, and the check of the tree."""
    refused = [testing.captured(functools.partial(vmlinux.main, list(words)))[0] for words in USAGE_WORDS]
    expect("main refuses each usage error", refused == [ExitCode.USAGE] * len(USAGE_WORDS))
    missing = testing.captured(functools.partial(vmlinux.main, ["--write", "--dump", "/proc/no-such-dump"]))[0]
    expect("a dump that cannot be read is a missing input", missing == ExitCode.MISSING_INPUT)
    checked = testing.captured(functools.partial(vmlinux.main, ["--check"]))[0]
    expect("the check of the tree passes", checked == ExitCode.OK)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (end_cases, write_cases, tree_cases, command_cases))
