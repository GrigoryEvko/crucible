"""The test of the owned temporary directories and of their sweep (assay.core.scratch).

`guard selftest tests.core.test_scratch` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.  Each case works in a private
directory, so it reads and removes no entry of the temporary directory of
the host.
"""

import os
import tempfile
from pathlib import Path

from assay.core import scratch, testing

LABEL = "test-scratch"


def ended_pid() -> int:
    """Return the PID of a child that ended and that its parent reaped, so no process holds it."""
    child = os.fork()
    if child == 0:
        os._exit(0)
    os.waitpid(child, 0)
    return child


def owned_cases(expect: testing.Expect) -> None:
    """Check that an owned directory has the name of its process, and that the block removes its tree."""
    with tempfile.TemporaryDirectory(prefix="test-scratch-root-") as root_text:
        root = Path(root_text)
        with scratch.owned_directory(LABEL, root) as directory:
            (directory / "inner").mkdir()
            (directory / "inner" / "file").write_text("x", encoding="utf-8")
            expect(
                "the name holds the label and the PID of the process",
                directory.name.startswith(scratch.owned_prefix(LABEL)),
            )
            expect("the directory lies in the root", directory.parent == root)
        expect("the end of the block removes the tree", list(root.iterdir()) == [])
        try:
            with scratch.owned_directory(LABEL, root):
                raise RuntimeError("a planted error of the block")
        except RuntimeError:
            pass
        expect("an exception of the block removes the tree too", list(root.iterdir()) == [])


def sweep_cases(expect: testing.Expect) -> None:
    """Check that a sweep removes the tree of an ended process, and keeps each other entry."""
    with tempfile.TemporaryDirectory(prefix="test-scratch-root-") as root_text:
        root = Path(root_text)
        ended = root / f"{LABEL}-{ended_pid()}-left"
        (ended / "inner").mkdir(parents=True)
        (ended / "inner" / "file").write_text("x", encoding="utf-8")
        live = root / f"{LABEL}-{os.getppid()}-live"
        live.mkdir()
        other_label = root / f"other-{ended_pid()}-left"
        other_label.mkdir()
        no_pid = root / f"{LABEL}-name-left"
        no_pid.mkdir()
        a_file = root / f"{LABEL}-{ended_pid()}-file"
        a_file.write_text("x", encoding="utf-8")
        a_link = root / f"{LABEL}-{ended_pid()}-link"
        a_link.symlink_to(live)
        expect("the sweep removes one tree", scratch.sweep(LABEL, root) == 1)
        expect("the tree of the ended process is gone", not ended.exists())
        expect("the tree of a live process stays", live.is_dir())
        expect("a tree of another label stays", other_label.is_dir())
        expect("a name with no PID stays", no_pid.is_dir())
        expect("a file stays", a_file.is_file())
        expect("a symbolic link stays", a_link.is_symlink())
        with scratch.owned_directory(LABEL, root):
            pass
        expect(
            "an owned directory sweeps its label first, and removes its own tree",
            sorted(path.name for path in root.iterdir())
            == sorted(path.name for path in (live, other_label, no_pid, a_file, a_link)),
        )


def name_cases(expect: testing.Expect) -> None:
    """Check the reading of the PID of a name."""
    expect("a name LABEL-PID-... gives its PID", scratch.owner_of(f"{LABEL}-123-x", LABEL) == 123)
    expect("a name with no part after the PID gives none", scratch.owner_of(f"{LABEL}-123", LABEL) is None)
    expect("a name of another label gives none", scratch.owner_of("other-123-x", LABEL) is None)
    expect("a part that is no number gives none", scratch.owner_of(f"{LABEL}-12a-x", LABEL) is None)
    expect("the PID of this process runs", not scratch.has_ended(os.getpid()))
    expect("the PID of a reaped child has ended", scratch.has_ended(ended_pid()))


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (owned_cases, sweep_cases, name_cases))
