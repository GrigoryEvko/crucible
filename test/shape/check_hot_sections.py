"""Check that no function of a hot path stands in the cold section of an object of the product.

usage: check_hot_sections.py BUILD_DIR SOURCE_ROOT

Claim
    GCC puts a function with the mark cold into the section .text.unlikely and
    compiles it for size.  It does the same with a function that calls such a
    function on each of its paths, and with a function that has only cold
    callers in its unit.  So one mark can move a whole hot path there, with no
    warning and with the same results.  The pin of a stage thread had the mark,
    and the four stages of the background pipeline were code for size.  Each
    function of HOT must stand in a section of the hot code.

    GCC splits a function into a hot part and a cold part, and it splits off
    the rare half of a function that it puts into its callers.  These parts have
    the suffixes of PARTS.  They belong into the cold section, so the check does
    not read them.

    GCC can also put a whole function of HOT into its one caller.  The lambdas in
    its body can then stand alone, with the name of the function in their own, so
    each of them counts as a body of the function.

Objects
    The compile database of the build names the object of each source of HOT.
    Only a release build with no profile registers the check.  A debug build
    puts no function into the cold section for its callers, and a profile can
    rightly place a function there that ran rarely.

Verdict
    Exit 0 when the claim holds.  Exit 1 when a function of HOT stands in the
    cold section, when an object holds no body of it, or when an object is not
    there, and 2 on a usage error.  Complexity: linear in the symbols of the
    objects.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

# The hot functions of each source: the body of the thread of a stage, which holds the stage, and the two stages that
# stand out of it as functions of their own.  A name with its scopes names one function or template.  A name with no
# scope names a member of a class template, whose symbol holds the arguments of the class before the name.
HOT = {
    "src/BackgroundThread.cpp": (
        "run_threaded_stage_",
        "crucible::BackgroundThread::Pipeline::BuildTraceFn",
        "crucible::BackgroundThread::Pipeline::MakeRegionFn",
    ),
}
COLD_SECTION = ".text.unlikely"
# The suffixes of the parts that GCC splits off a function: the cold part, and the rare half of a partial inline.
PARTS = (".cold", ".part.")


def is_body_of(symbol: str, name: str) -> bool:
    """Return True for the symbol of a function with a name of HOT or of a lambda in it, and False for a part."""
    if any(part in symbol for part in PARTS):
        return False
    scopes = name.split("::")
    mangled = "".join(f"{len(scope)}{scope}" for scope in scopes)
    return mangled in symbol if len(scopes) == 1 else symbol.startswith((f"_ZN{mangled}", f"_ZZN{mangled}"))


def object_of(build: Path, source: Path) -> Path | None:
    """Return the object of a source in the compile database of a build, or None when the build has none."""
    from assay.readers import compdb

    for entry in compdb.entries(build):
        if Path(entry.file) == source and entry.output is not None:
            return build / entry.output
    return None


def problems_of(build: Path, root: Path, source: str, names: tuple[str, ...]) -> list[str]:
    """Return each problem of the hot functions of one source (the claim)."""
    from assay.readers import elf

    path = object_of(build, root / source)
    if path is None or not path.is_file():
        return [f"{source}: the build holds no object of it.  Build the tree first"]
    member = elf.members(path)[0]
    sections = member.sections()
    functions = [symbol for symbol in member.symbols() if symbol.is_defined and symbol.is_function]
    problems: list[str] = []
    for name in names:
        bodies = [symbol for symbol in functions if is_body_of(symbol.name, name)]
        if not bodies:
            problems.append(f"{source}: the object holds no body of {name}.  Correct its row of HOT")
        cold = [symbol for symbol in bodies if sections[symbol.section].name.startswith(COLD_SECTION)]
        if cold:
            problems.append(
                f"{source}: {len(cold)} of {len(bodies)} bodies of {name} stand in the cold section, "
                f"{sum(symbol.size for symbol in cold)} bytes.  Find the function with the mark cold that each of "
                "their paths calls, and take the mark from it"
            )
    return problems


def main(arguments: list[str]) -> int:
    """Check the hot functions of each source, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_hot_sections.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    build, root = options.build.resolve(), options.root.resolve()
    sys.path.insert(0, str(root / "utils"))
    problems = [problem for source, names in HOT.items() for problem in problems_of(build, root, source, names)]
    for problem in problems:
        print(f"check_hot_sections: {problem}")
    if problems:
        return 1
    print(f"check_hot_sections: {sum(map(len, HOT.values()))} hot functions stand in the hot code.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
