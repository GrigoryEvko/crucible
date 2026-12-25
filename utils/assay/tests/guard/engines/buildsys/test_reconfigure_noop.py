"""The test of the dependency lists that the rule reconfigure-noop reads (assay.guard.engines.buildsys.reconfigure_noop).

`guard selftest tests.guard.engines.buildsys.test_reconfigure_noop` runs the
test.  It makes a small CMake project with one edge whose dependency file
names a header that is not on the disk, and it runs the rule on the build.
The cmake and the ninja are those of the plants of the rule.  Exit 0 when each
case holds, else 1.
"""

import sys
import tempfile
from pathlib import Path
from unittest import mock

from assay.core import testing
from assay.guard.engines.buildsys import build_graph, reconfigure_noop
from assay.readers import cmake as cmake_reader

# The edge gone.out has a dependency file that names a header that is not on the disk.  PART is ALL when the default
# build makes the edge, and it is empty when only a build of the target gone makes it.
PROJECT = """\
cmake_minimum_required(VERSION 3.27)
project(reconfigure_noop_lists NONE)
add_custom_command(OUTPUT kept.txt COMMAND touch kept.txt)
add_custom_target(kept ALL DEPENDS kept.txt)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/gone.in" CONTENT "gone.out: ${CMAKE_BINARY_DIR}/no-such-header.h\\n")
add_custom_command(OUTPUT gone.out COMMAND cp gone.in gone.d COMMAND touch gone.out DEPFILE gone.d)
add_custom_target(gone PART DEPENDS gone.out)
"""


def kinds_of(part: str) -> list[str]:
    """Build the edge gone.out of a project one time, run the rule on the build, and return the kinds of its findings.

    Raises:
        NotApplicable: If the host has no cmake or no ninja for the plants
    """
    with tempfile.TemporaryDirectory(prefix="test-reconfigure-noop-") as scratch_text:
        scratch = Path(scratch_text)
        plant = scratch / "plant-lists"
        plant.mkdir()
        (plant / reconfigure_noop.PROJECT_PLANT).write_text(PROJECT.replace("PART", part), encoding="utf-8")
        (plant / "build.txt").write_text("format 1\n", encoding="utf-8")
        context = reconfigure_noop.plant_context(plant, scratch / "tree")
        build = context.require_build()
        cmake = cmake_reader.cache(build)["CMAKE_COMMAND"].value
        made = reconfigure_noop.run_step([cmake, "--build", str(build), "--target", "gone"])
        if not made.has_passed:
            return [f"the target gone does not build: {made.output}"]
        return sorted(finding.kind for finding in reconfigure_noop.evaluate(context, []))


def list_cases(expect: testing.Expect) -> None:
    """Judge the list of an edge that each build runs, and give no finding for the list of an edge that none runs.

    The rule reads the dependency log one time when an edge ran, and it does not read it when no edge ran.
    """
    read = build_graph.missing_dependencies
    with mock.patch.object(build_graph, "missing_dependencies", side_effect=read) as reads:
        kinds = kinds_of("ALL")
        expect(
            f"an edge of the default build with a missing dependency is an error, and it runs in each build: {kinds}",
            kinds == ["dirty-edge", "dirty-edge", "missing-dependency"] and reads.call_count == 1,
        )
        reads.reset_mock()
        kinds = kinds_of("")
        expect(
            f"an old list of an output that the default build does not make gives no finding, and with no edge that ran "
            f"the rule reads no list: {kinds}, {reads.call_count} reads",
            kinds == [] and reads.call_count == 0,
        )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (list_cases,))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
