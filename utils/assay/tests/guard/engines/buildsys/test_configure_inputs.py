"""The test of the inputs that a configure reads and that no edge of the build names.

`guard selftest tests.guard.engines.buildsys.test_configure_inputs` runs the
test.  It makes a small CMake project with parts of the tree: the glob and the
check of the negative fixtures of test/CMakeLists.txt, and the modules
cmake/PatchedGccProbe.cmake and cmake/CrucibleBpf.cmake with cmake/probes/.
Programs that only answer stand for the compilers.  Ninja must configure the
project again after an edit of a probe, and a build with an unregistered
fixture must fail.  The cmake and the ninja are those of the plants of the rule
reconfigure-noop.  Exit 0 when each case holds, else 1.
"""

import re
import shutil
import sys
import tempfile
from pathlib import Path

from assay.core import testing
from assay.guard.engines.buildsys import reconfigure_noop
from assay.readers import cmake as cmake_reader

ROOT = Path(__file__).resolve().parents[6]
# The glob of test/CMakeLists.txt that finds the negative fixtures, and the check that refuses one with no registration.
FIXTURE_GLOB = re.compile(r"^file\(GLOB _crucible_neg_sources .*\)\n", re.MULTILINE)
FIXTURE_CHECK = re.compile(r"^get_property\(neg_registered_sources .*?^endif\(\)\n(?=\n)", re.MULTILINE | re.DOTALL)
FIXTURES = "sample_neg"
REGISTERED = "neg_registered.cpp"
# The two probes: one of the patched GCC, and the one of the BPF compiler.
PROBES = ("contract_cache.cpp", "bpf_line_prefix_map.c")
BPF_COMPILER = "bpf-compiler"
# Write the text that the probe looks for into the object, which is the last argument.
BPF_COMPILER_TEXT = f'#!/bin/sh\nfor object; do :; done\necho ./cmake/probes/{PROBES[1]} > "$object"\n'
PROJECT = f"""\
cmake_minimum_required(VERSION 3.27)
project(configure_inputs NONE)
GLOB
set_property(DIRECTORY APPEND PROPERTY CRUCIBLE_NEG_REGISTERED_SOURCES
  "${{CMAKE_CURRENT_SOURCE_DIR}}/{FIXTURES}/{REGISTERED}")
CHECK
include(cmake/PatchedGccProbe.cmake)
crucible_compile_gcc_probe(true {PROBES[0]} exit_code output)
option(CRUCIBLE_HAVE_BPF "No BPF program" OFF)
include(cmake/CrucibleBpf.cmake)
_crucible_probe_bpf_line_prefix_map("${{CMAKE_SOURCE_DIR}}/{BPF_COMPILER}")
"""


def write_plant(plant: Path) -> None:
    """Write the project and the parts of the tree that it reads into the directory PLANT.

    An empty file stands for cmake/JobPools.cmake, which runs a tool of the tree.

    Raises:
        ValueError: If test/CMakeLists.txt does not hold the glob or the check one time
    """
    text = (ROOT / "test" / "CMakeLists.txt").read_text(encoding="utf-8")
    parts = [pattern.findall(text) for pattern in (FIXTURE_GLOB, FIXTURE_CHECK)]
    if [len(part) for part in parts] != [1, 1]:
        message = "test/CMakeLists.txt does not hold the glob and the check of the negative fixtures one time each"
        raise ValueError(f"{message}.  Correct the patterns of this test.")
    shutil.copytree(ROOT / "cmake" / "probes", plant / "cmake" / "probes")
    for module in ("CompilerIdentity.cmake", "PatchedGccProbe.cmake", "CrucibleBpf.cmake"):
        shutil.copyfile(ROOT / "cmake" / module, plant / "cmake" / module)
    (plant / "cmake" / "JobPools.cmake").touch()
    (plant / FIXTURES).mkdir()
    (plant / FIXTURES / REGISTERED).touch()
    (plant / BPF_COMPILER).write_text(BPF_COMPILER_TEXT, encoding="utf-8")
    (plant / BPF_COMPILER).chmod(0o755)
    project = PROJECT.replace("GLOB\n", parts[0][0]).replace("CHECK\n", parts[1][0])
    (plant / reconfigure_noop.PROJECT_PLANT).write_text(project, encoding="utf-8")


def input_cases(expect: testing.Expect) -> None:
    """Edit a probe and add a fixture with no registration, and hold what the next build does."""
    with tempfile.TemporaryDirectory(prefix="test-configure-inputs-") as scratch:
        plant = Path(scratch) / "plant-inputs"
        plant.mkdir()
        write_plant(plant)
        tree = Path(scratch) / "tree"
        build = reconfigure_noop.plant_context(plant, tree).require_build()
        cmake = cmake_reader.cache(build)["CMAKE_COMMAND"].value

        def next_build() -> tuple[str, bool]:
            """Build the project, and return the output of a build that fails, or else an empty text.

            The second value tells whether the build wrote build.ninja, as each configure does.
            """
            before = (build / "build.ninja").stat().st_mtime_ns
            step = reconfigure_noop.run_step([cmake, "--build", str(build)])
            return "" if step.has_passed else step.output, (build / "build.ninja").stat().st_mtime_ns != before

        problem, is_configured = next_build()
        expect(f"a build with no change passes and configures nothing{problem}", not problem and not is_configured)
        for probe in PROBES:
            with (tree / "cmake" / "probes" / probe).open("a", encoding="utf-8") as file:
                file.write("// One more line\n")
            problem, is_configured = next_build()
            expect(f"a build after an edit of {probe} configures again{problem}", not problem and is_configured)
        (tree / FIXTURES / "neg_unregistered.cpp").touch()
        problem, _ = next_build()
        expect(
            "a build with an unregistered fixture fails and names it",
            "neg_unregistered.cpp" in problem and "registration" in problem,
        )


def main(argv: list[str]) -> int:
    """Run the cases, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (input_cases,))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
