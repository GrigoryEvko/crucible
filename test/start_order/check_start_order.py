"""Read the start functions of the archives of the base and the product core, and refuse each one out of its section.

usage: check_start_order.py BUILD_DIR SOURCE_ROOT [--self-test]

Steps
    include/foundation/StartOrder.h states each start step of the process as
    an enumerator of StartStep, whose value is its priority in the
    constructor attribute of GCC (STEP_PATTERN).
Sections
    GCC puts a start function of the priority N into the section
    .init_array.N, with five digits, and a start function of no priority into
    .init_array.  The priorities 0 to 100 belong to the implementation, such
    as the start functions of a sanitizer, and the check reads no such
    section (RESERVED_PRIORITY).
Refusals
    The check reads each member of the archives of ARCHIVES, and it refuses:
    - a section .init_array: a start function that runs among the
      constructors with no priority.  GCC drops the priority of an attribute
      on a later declaration of the function, so the form hides the drop
    - a priority above the reserved ones that no step states
    - a step whose priority no member holds, or that two members hold.
Self-test
    The check compiles a unit whose start function takes its attribute on a
    later declaration, with the compiler of the build.  It must refuse that
    unit, and accept the unit with the attribute on the first declaration.
"""

from __future__ import annotations

import re
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from pathlib import Path

ARCHIVES = ("libfoundation.a", "libfoundation_memory.a", "libfixy.a", "libcrucible.a")
DEFAULT_SECTION = ".init_array"
PRIORITY_PATTERN = re.compile(r"^\.init_array\.(\d{5})$")
STEP_PATTERN = re.compile(r"^\s+([a-z_]+) = (\d+),$", re.MULTILINE)
RESERVED_PRIORITY = 100
SELF_TEST_FLAG = "--self-test"
LATER_DECLARATION = """\
namespace start_probe {
int seen = 0;
void later_step() noexcept;
[[gnu::constructor(108)]] void later_step() noexcept { seen = 1; }
}  // namespace start_probe
"""
FIRST_DECLARATION = """\
namespace start_probe {
int seen = 0;
[[gnu::constructor(108)]] void first_step() noexcept;
void first_step() noexcept { seen = 1; }
}  // namespace start_probe
"""


def stated_steps(root: Path) -> dict[int, str]:
    """Return the name of each start step of StartOrder.h by its priority.

    Args:
        root: The root of the source tree

    Returns:
        The name of each step by its priority

    Raises:
        ValueError: If the header states no step, or two steps of one priority
    """
    text = root.joinpath("include/foundation/StartOrder.h").read_text()
    body = text.split("enum class StartStep : int {", 1)[1].split("};", 1)[0]
    steps: dict[int, str] = {}
    for name, value in STEP_PATTERN.findall(body):
        if int(value) in steps:
            raise ValueError(f"the steps {steps[int(value)]} and {name} of StartOrder.h state the priority {value}")
        steps[int(value)] = name
    if not steps:
        raise ValueError("include/foundation/StartOrder.h states no start step: read the enum StartStep")
    return steps


def start_sections(paths: Sequence[Path]) -> tuple[dict[int, list[str]], list[str]]:
    """Return the members of each priority above the reserved ones, and each start function of no priority.

    Args:
        paths: The archives or the objects to read

    Returns:
        The members of each priority, and a line for each start function of the section .init_array

    Complexity: linear in the sections and the relocations of the members.
    """
    from assay.readers import elf

    by_priority: dict[int, list[str]] = {}
    unprioritized: list[str] = []
    for path in paths:
        for member in elf.members(path):
            for section in member.sections():
                if section.name == DEFAULT_SECTION:
                    functions = sorted(
                        relocation.symbol
                        for relocation in member.relocations()
                        if relocation.section == DEFAULT_SECTION
                    )
                    unprioritized.append(f"{member.where}: {', '.join(functions) or 'a function'}")
                    continue
                matched = PRIORITY_PATTERN.match(section.name)
                if matched is not None and int(matched.group(1)) > RESERVED_PRIORITY:
                    by_priority.setdefault(int(matched.group(1)), []).append(member.where)
    return by_priority, unprioritized


def refusals(steps: dict[int, str], by_priority: dict[int, list[str]], unprioritized: Sequence[str]) -> list[str]:
    """Return a line for each start function that leaves its stated section.

    Args:
        steps: The name of each start step by its priority
        by_priority: The members of each priority above the reserved ones
        unprioritized: A line for each start function of the section .init_array

    Returns:
        A line for each refusal, empty when each start function sits in its section
    """
    found = [
        f"{line} runs among the constructors with no priority.  Put the attribute [[gnu::constructor(priority)]] "
        "on the first declaration of the function: GCC drops the priority of an attribute on a later declaration"
        for line in unprioritized
    ]
    for priority, members in sorted(by_priority.items()):
        if priority not in steps:
            found.append(f"{', '.join(members)}: the priority {priority} is no start step of StartOrder.h")
        elif len(members) > 1:
            found.append(f"{', '.join(members)}: two start functions hold the step {steps[priority]}")
    for priority, name in sorted(steps.items()):
        if priority not in by_priority:
            found.append(f"the step {name} of StartOrder.h has no start function at the priority {priority}")
    return found


def compiler_of(build: Path) -> str:
    """Return the C++ compiler of the build, from its cache.

    Raises:
        ValueError: If the cache names no compiler
    """
    for line in build.joinpath("CMakeCache.txt").read_text().splitlines():
        if line.startswith("CMAKE_CXX_COMPILER:"):
            return line.split("=", 1)[1]
    raise ValueError(f"{build}/CMakeCache.txt names no CMAKE_CXX_COMPILER: configure the build first")


def self_test(build: Path) -> int:
    """Compile the two forms of a start function, and confirm that the check refuses only the later declaration.

    Returns:
        0 when the check refuses the later declaration and accepts the first one, and 1 otherwise
    """
    compiler = compiler_of(build)
    with tempfile.TemporaryDirectory(prefix="start-order-") as scratch:
        verdicts = []
        for name, text in (("later", LATER_DECLARATION), ("first", FIRST_DECLARATION)):
            source = Path(scratch, f"{name}.cpp")
            source.write_text(text)
            obj = Path(scratch, f"{name}.o")
            subprocess.run([compiler, "-std=c++26", "-O1", "-c", str(source), "-o", str(obj)], check=True)
            _, unprioritized = start_sections([obj])
            verdicts.append(bool(unprioritized))
    if verdicts != [True, False]:
        print(
            f"check_start_order: the self-test read {verdicts} for the later and the first declaration, and it "
            "needs [True, False]",
            file=sys.stderr,
        )
        return 1
    print("check_start_order: the self-test refuses the later declaration and accepts the first one")
    return 0


def main(arguments: Sequence[str]) -> int:
    """Run the check or its self-test.

    Args:
        arguments: BUILD_DIR SOURCE_ROOT, and --self-test for the self-test

    Returns:
        0 when each start function sits in its section, 1 for a refusal, and 2 for a wrong call
    """
    is_self_test = SELF_TEST_FLAG in arguments
    paths = [word for word in arguments if word != SELF_TEST_FLAG]
    if len(paths) != 2:
        print(__doc__.splitlines()[2], file=sys.stderr)
        return 2
    build, root = Path(paths[0]).resolve(), Path(paths[1]).resolve()
    sys.path.insert(0, str(root / "utils"))
    if is_self_test:
        return self_test(build)
    steps = stated_steps(root)
    by_priority, unprioritized = start_sections([build / archive for archive in ARCHIVES])
    found = refusals(steps, by_priority, unprioritized)
    for line in found:
        print(f"check_start_order: {line}", file=sys.stderr)
    if found:
        return 1
    print(f"check_start_order: each of the {len(steps)} start steps sits in its section")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
