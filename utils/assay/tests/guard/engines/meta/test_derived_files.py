"""The test of the processes of the rule derived-files (assay.guard.engines.meta.derived_files, the build).

`guard selftest tests.guard.engines.meta.test_derived_files` runs the test.
Planted parts stand for the targets, so the test reads no parse tree and no
build.  The plants of the rule hold the targets that read no build.  Exit 0
when each case holds, else 1.
"""

import os
import sys
import threading
from pathlib import Path
from unittest import mock

from assay.core import report as check_report
from assay.core import testing
from assay.guard.engines.meta import derived_files
from assay.guard.engines.meta.runner import MetaContext

SOURCE = check_report.Finding("error", "source.txt", 0, derived_files.RULE, "a planted error of the sources")
REASON = "the planted build does not apply"


def red_part(context: MetaContext) -> derived_files.BuildPart:
    """Return one error that names the build directory and the process that ran the part."""
    message = f"{context.build_dir} in {os.getpid()}"
    return [check_report.Finding("error", "build.txt", 0, derived_files.RULE, message)], None


def skipped_part(context: MetaContext) -> derived_files.BuildPart:
    """Return no finding, and the reason why the build of the context does not apply."""
    return [], f"{REASON}: {context.build_dir}"


def judged(build_dir: Path | None) -> tuple[list[check_report.Finding], str]:
    """Run the rule with the planted parts on a build directory, and return its findings and its output."""
    found: list[check_report.Finding] = []

    def run() -> int:
        """Keep the findings of the rule."""
        found.extend(derived_files.findings(MetaContext(Path("/planted"), build_dir)))
        return 0

    parts = {"red": red_part, "skipped": skipped_part}
    with (
        mock.patch.object(derived_files, "applies"),
        mock.patch.object(derived_files, "source_parts", return_value=[SOURCE]),
        mock.patch.object(derived_files, "BUILD_PARTS", parts),
    ):
        _, output = testing.captured(run)
    return found, output


def process_cases(expect: testing.Expect) -> None:
    """Hold the findings of the parts with a build, with no build, and in a process with a second thread."""
    build = Path("/planted/build")
    found, output = judged(build)
    message = found[-1].message if found else ""
    expect(
        "with a build, the findings of the sources come first, and then the error of a part in its own process",
        found[:1] == [SOURCE]
        and len(found) == 2
        and message.startswith(f"{build} in ")
        and str(os.getpid()) != message.split()[-1],
    )
    expect("the plain line names the part that did not compare its target", f"skipped.  skipped: {REASON}" in output)
    found, _ = judged(None)
    expect("with no build, each part runs in this process", found[-1].message == f"None in {os.getpid()}")
    done = threading.Event()
    waiting = threading.Thread(target=done.wait)
    waiting.start()
    try:
        found, _ = judged(build)
    finally:
        done.set()
        waiting.join()
    expect("a process with a second thread runs each part itself", found[-1].message == f"{build} in {os.getpid()}")


def main(argv: list[str]) -> int:
    """Run the cases, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (process_cases,))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
