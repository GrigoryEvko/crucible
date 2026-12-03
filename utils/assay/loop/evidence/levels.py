"""levels — compare the output digests of the tests of two builds of one tree at two x86 levels (the level leg).

Rule
    An output of the engine has the same bits at each x86 level, v1 to v4.  A
    test prints the digest of an output through output_digest of
    fixy/check/Check.h (assay.loop.evidence.repetition, the digests).  So each
    NAME of a digest line has one value in the builds of each level.

Builds
    The command takes two builds of the tree: BUILDS, the build of the preset
    release-v3 and the build of the preset bench, which builds at the level of
    the host.  The nightly entry builds each of them before its steps, so the
    step of this command takes the builds of the commit.  `--build-dir` gives
    two other builds.  A build with no test list of ctest is missing, and the
    command then compares nothing.

Run
    In each build the command runs each test with the label LABEL through ctest,
    with the output limit of the repetition runner, and reads the digest lines
    of each test from the JUnit report.  For each test and NAME of the two
    builds it compares the values.  A NAME with two values in one run, a NAME
    with another value in the other build, and a NAME of one build only are
    findings, each with its values and its two builds.

Complexity: one ctest run in each build, and linear in the bytes of the outputs.

`guard selftest tests.loop.evidence.test_levels` does a test of the module.
"""

import subprocess
from collections.abc import Mapping
from pathlib import Path

from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import affected
from assay.loop.evidence import repetition
from assay.readers import ctest as ctest_reader

# The label of a test that prints digest lines, and the two builds of the tree that the command compares (the builds).
LABEL = "output_digest"
BUILDS = ("build-release-v3", "build-bench")

# The values of each NAME of each test of one build.
Values = Mapping[str, Mapping[str, frozenset[str]]]


def values_of(output: str) -> dict[str, frozenset[str]]:
    """Return the values of each NAME of the digest lines of one output (the run).

    Complexity: linear in the bytes of the output.
    """
    found: dict[str, set[str]] = {}
    for value, name in repetition.DIGEST_LINE.findall(output):
        found.setdefault(name, set()).add(value)
    return {name: frozenset(values) for name, values in found.items()}


def findings(left: tuple[str, Values], right: tuple[str, Values]) -> list[str]:
    """Return a line for each NAME whose values differ between two builds or in one run (the run).

    Complexity: linear in the names of the two builds.
    """
    (left_build, left_values), (right_build, right_values) = left, right
    lines: list[str] = []
    for test in sorted(set(left_values) | set(right_values)):
        left_names, right_names = left_values.get(test, {}), right_values.get(test, {})
        for name in sorted(set(left_names) | set(right_names)):
            left_found, right_found = left_names.get(name, frozenset()), right_names.get(name, frozenset())
            if len(left_found) == 1 and left_found == right_found:
                continue
            lines.append(
                f"the test {test} gives the output {name} the values {sorted(left_found)} in {left_build} and "
                f"{sorted(right_found)} in {right_build}"
            )
    return lines


def run_build(build_dir: Path, state_dir: Path) -> dict[str, dict[str, frozenset[str]]]:
    """Run each test with the label LABEL in one build, and return the values of its digest lines (the run).

    Raises:
        ctest_reader.CtestError: If ctest gives no JUnit report that reads
    """
    report = state_dir / f"levels-{build_dir.name}.xml"
    report.unlink(missing_ok=True)
    command = [
        affected.build_program(build_dir, "ctest"),
        "--test-dir",
        str(build_dir),
        "--label-regex",
        f"^{LABEL}$",
        "--output-junit",
        str(report),
        *repetition.ROUND_ARGUMENTS,
    ]
    subprocess.run(command, check=False)
    return {test: values_of(output) for test, output in ctest_reader.outputs(report).items()}


def run(build_dirs: tuple[Path, Path], state_dir: Path) -> ExitCode:
    """Run the tests of the label in the two builds and report each finding (the run).

    Returns:
        OK with no finding, FINDINGS with one, MISSING_INPUT when a build or its report is missing
    """
    for build_dir in build_dirs:
        if not (build_dir / "CTestTestfile.cmake").is_file():
            check_report.write_line(f"loop evidence levels: the build {build_dir} is missing", is_error=True)
            return ExitCode.MISSING_INPUT
    state_dir.mkdir(parents=True, exist_ok=True)
    try:
        left, right = (run_build(build_dir, state_dir) for build_dir in build_dirs)
    except ctest_reader.CtestError as problem:
        check_report.write_line(f"loop evidence levels: {problem}", is_error=True)
        return ExitCode.MISSING_INPUT
    lines = findings((build_dirs[0].name, left), (build_dirs[1].name, right))
    for line in lines:
        check_report.write_line(f"loop evidence levels: {line}", is_error=True)
    check_report.write_line(
        f"loop evidence levels: {len(left)} and {len(right)} tests of the label {LABEL}, {len(lines)} findings"
    )
    return ExitCode.FINDINGS if lines else ExitCode.OK
