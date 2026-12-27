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
from assay.guard.engines.buildsys import build_graph, reconfigure_noop, runner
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


def planted_project(scratch: Path, part: str) -> tuple[runner.BuildContext, Path, str]:
    """Plant and configure the project in a scratch directory, and return its context, its build and its cmake.

    Raises:
        NotApplicable: If the host has no cmake or no ninja for the plants
    """
    plant = scratch / "plant-lists"
    plant.mkdir()
    (plant / reconfigure_noop.PROJECT_PLANT).write_text(PROJECT.replace("PART", part), encoding="utf-8")
    (plant / "build.txt").write_text("format 1\n", encoding="utf-8")
    context = reconfigure_noop.plant_context(plant, scratch / "tree")
    build = context.require_build()
    return context, build, cmake_reader.cache(build)["CMAKE_COMMAND"].value


def kinds_of(part: str) -> list[str]:
    """Build the edge gone.out of a project one time, run the rule on the build, and return the kinds of its findings."""
    with tempfile.TemporaryDirectory(prefix="test-reconfigure-noop-") as scratch:
        context, build, cmake = planted_project(Path(scratch), part)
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


def state_cases(expect: testing.Expect) -> None:
    """Hold settled_state(): a build that runs nothing keeps it, and an edge and a configure change it."""
    with tempfile.TemporaryDirectory(prefix="test-reconfigure-noop-") as scratch:
        _, build, cmake = planted_project(Path(scratch), "")

        def state_after(*words: str) -> str:
            """Run the cmake of the project with the words, and return the state of the build."""
            made = reconfigure_noop.run_step([cmake, *words])
            return reconfigure_noop.settled_state(build) if made.has_passed else f"{words} fails: {made.output}"

        built = state_after("--build", str(build))
        expect("a second build that runs no edge keeps the state", state_after("--build", str(build)) == built)
        edge = state_after("--build", str(build), "--target", "gone")
        expect("an edge that runs changes the state", edge != built and state_after("--build", str(build)) == edge)
        expect("a configure changes the state", state_after("-S", str(build.parent), "-B", str(build)) != edge)


def link_cases(expect: testing.Expect) -> None:
    """Hold read_links(): each link of the tree with its target, and no entry behind the link of a folder."""
    with tempfile.TemporaryDirectory(prefix="test-reconfigure-links-") as scratch:
        build = Path(scratch) / "build"
        (build / "deep" / "folder").mkdir(parents=True)
        (build / "deep" / "plain.txt").touch()
        targets = {
            build / "to-file": "deep/plain.txt",
            build / "to-folder": "deep",
            build / "deep" / "folder" / "to-nothing": "no-such-file",
        }
        for link, target in targets.items():
            link.symlink_to(target)
        found = reconfigure_noop.read_links(build)
        expect(
            f"each link has its target, also one with no target file, and a linked folder is not entered: {sorted(found)}",
            {path: state.target for path, state in found.items()} == {str(k): v for k, v in targets.items()},
        )
        (build / "to-file").unlink()
        (build / "to-file").symlink_to("deep/plain.txt")
        again = reconfigure_noop.read_links(build)
        changed = {path for path in found if again[path] != found[path]}
        expect("only a link that is made again has a new state", changed == {str(build / "to-file")})
        expect("a folder that is not there has no link", reconfigure_noop.read_links(build / "gone") == {})


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (list_cases, state_cases, link_cases))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
