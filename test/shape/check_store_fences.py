"""Compile the forms that store past the caches, and check that a fence follows each such store on each path.

usage: check_store_fences.py BUILD_DIR SOURCE_ROOT

Claim
    A store past the caches (movnti, movntdq, vmovntdq and the forms of the
    other element types) is weakly ordered on x86-64.  A thread that sees a
    later release store can then read the old bytes of the range, unless a
    store fence stands between the two.  No test of the bytes can see a
    missing fence, because each thread sees its own stores in their order.
    So the check reads the code: in each probe function, no path from a store
    past the caches reaches the end of the function, a call or the marker of
    a release store with no sfence and no mfence on it.

Probes
    test/shape/store_fences.cpp holds the probes: a copy of the forms with a
    stream threshold of 0, a fill past the caches, a StreamBatch that its end()
    or its scope ends, a run of PastCacheStores that a release store follows,
    and a run with no fence, the control.  Each probe with a release
    store has the marker right before that store, a test with the immediate
    MARKER.  The check must find a store past the caches in each probe, and
    it must refuse the control, so it cannot pass on code that it does not
    read.

Compile
    The check compiles the source with its own command of the compile
    database of the build at each level of LEVELS, because the forms of each
    level are other code.  Only a release build registers the check, and the
    check refuses a build at a level below -O2.  On aarch64 a store of the
    forms goes through the caches, so the directory registers no such check
    there.

Verdict
    Exit 0 when the claim holds at each level.  Exit 1 when a path has no
    fence, a probe has no store past the caches, the source does not compile
    or the build is below -O2, and 2 on a usage error.  Complexity: one
    compile and one disassembly for each level, and one walk of the function
    for each store past the caches.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

SOURCE = "test/shape/store_fences.cpp"
LEVELS = ("x86-64", "x86-64-v2", "x86-64-v3", "x86-64-v4")
STEADY_LEVELS = ("-O2", "-O3")
# The words of the command of the source that the compile drops: the level, and the plugin with the macro that turns its
# pragmas and attributes on.  GCC refuses those with no plugin (the compile).
DROPPED_PREFIXES = ("-march=", "-mtune=", "-fplugin")
DROPPED_WORDS = frozenset({"-DCRUCIBLE_QUARANTINE_ACTIVE"})
NAMESPACE = "crucible::shape::"
FENCED = (
    "copy_past_caches",
    "copy_then_publish",
    "fill_past_caches",
    "end_batch_then_publish",
    "leave_batch_then_publish",
    "store_lines_then_publish",
)
CONTROL = "store_lines_with_no_fence"
PAST_CACHE_PREFIXES = ("movnt", "vmovnt")
# A load past the caches has the prefix of a store too.
PAST_CACHE_LOADS = ("movntdqa", "vmovntdqa")
FENCES = frozenset({"sfence", "mfence"})
# The immediate of the test before each release store of a probe (the probes).
MARKER = 0x5EFE7CE


def compile_at(build: Path, source: str, level: str, obj: Path) -> None:
    """Compile a source at one x86-64 level with its own command of the build.

    Raises:
        RuntimeError: If the database holds no command of the source, the build compiles at a level below -O2, or the
            source does not compile
    """
    from assay.readers import compdb

    entry = next((item for item in compdb.entries(build) if item.file.endswith("/" + source)), None)
    if entry is None:
        raise RuntimeError(f"the compile database of {build} holds no {source}")
    arguments = entry.argv()
    levels = [word for word in arguments if word.startswith("-O")]
    if not levels or levels[-1] not in STEADY_LEVELS:
        found = levels[-1] if levels else "no level"
        raise RuntimeError(f"the build compiles at {found}, and the check reads the code of -O2 and -O3 only")
    output = arguments.index("-o") + 1
    words = [
        str(obj) if index == output else word
        for index, word in enumerate(arguments)
        if not word.startswith(DROPPED_PREFIXES) and word not in DROPPED_WORDS
    ]
    done = subprocess.run([*words, f"-march={level}"], cwd=entry.directory, capture_output=True, text=True, check=False)
    if done.returncode != 0:
        raise RuntimeError(f"{source} does not compile at {level}:\n{done.stderr[-6000:]}")


def is_store_past_caches(instruction) -> bool:
    """Return True for a store past the caches."""
    mnemonic = instruction.mnemonic
    return mnemonic.startswith(PAST_CACHE_PREFIXES) and mnemonic not in PAST_CACHE_LOADS


def is_marker(instruction) -> bool:
    """Return True for the marker of a release store (the probes)."""
    from assay.readers import objdump

    return instruction.mnemonic == "test" and any(
        isinstance(operand, objdump.Immediate) and operand.value == MARKER for operand in instruction.operands
    )


def unfenced_ends(code) -> tuple[int, list[str]]:
    """Return the count of the stores past the caches of a function, and each end that one reaches with no fence.

    An end is a return, a jump out of the function, a call that returns or a marker.  Complexity: one walk of the function.
    """
    from assay.guard.engines.elf import codegen_shapes as shapes

    flow = shapes.flow_of(code)
    places = {
        (part, index): instruction for part, items in enumerate(flow.parts) for index, instruction in enumerate(items)
    }
    stores = [place for place, instruction in places.items() if is_store_past_caches(instruction)]
    open_edges = {
        place: () if places[place].mnemonic in FENCES else targets for place, targets in flow.successors.items()
    }
    ends = [
        places[place].shown
        for place in sorted(shapes.reachable(open_edges, stores))
        if places[place].mnemonic == "ret"
        or (place in flow.callees and not shapes.is_noreturn(flow.callees[place]))
        or is_marker(places[place])
    ]
    return len(stores), ends


def check_level(build: Path, level: str) -> list[str]:
    """Return each problem of the probes at one level (the claim, the probes)."""
    from assay.guard.engines.elf import codegen_shapes as shapes

    with tempfile.TemporaryDirectory(prefix="store-fences-") as scratch:
        obj = Path(scratch) / "unit.o"
        compile_at(build, SOURCE, level, obj)
        codes = shapes.codes_of(shapes.disassembled(obj))
    problems: list[str] = []
    for name in (*FENCED, CONTROL):
        code = codes.get(NAMESPACE + name)
        if code is None:
            problems.append(f"{level}: the object holds no function {name}")
            continue
        stores, ends = unfenced_ends(code)
        if stores == 0:
            problems.append(f"{level}: {name} holds no store past the caches, so the check reads nothing")
        elif name == CONTROL and not ends:
            problems.append(f"{level}: the control {name} has no fence, and the check does not refuse it")
        elif name != CONTROL and ends:
            problems.append(f"{level}: in {name}, a store past the caches reaches {ends[0]} with no store fence")
    return problems


def main(arguments: list[str]) -> int:
    """Check the probes at each level, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_store_fences.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    try:
        problems = [problem for level in LEVELS for problem in check_level(build, level)]
    except RuntimeError as problem:
        print(f"check_store_fences: {problem}")
        return 1
    for problem in problems:
        print(f"check_store_fences: {problem}")
    if problems:
        return 1
    print(
        f"check_store_fences: a fence follows each store past the caches of {len(FENCED)} probes at {len(LEVELS)} levels."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
