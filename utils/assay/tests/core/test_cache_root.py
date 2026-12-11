"""The test of the root of the caches as text (assay.core.cache_root), and its agreement with assay.core.cache.

`guard selftest tests.core.test_cache_root` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.
"""

import os
import sys
import tempfile
from pathlib import Path

from assay.core import cache, cache_root, proc, testing

# The masters of utils/bin, which each set the compiled cache.
MASTERS = ("guard", "loop", "setup")
UTILS = Path(__file__).resolve().parents[3]
# A child that runs the preamble of a master, or with "-" only sets the compiled cache, and then prints the label of
# the planted module.  Its words: the master or "-", the directory of the module, and the compiled cache.
CHILD = """
import runpy, sys
if sys.argv[1] == "-":
    sys.pycache_prefix = sys.argv[3]
else:
    runpy.run_path(sys.argv[1], run_name="__mp_main__")
sys.path.append(sys.argv[2])
import planted_module
print(planted_module.LABEL)
"""
# Two texts of the planted module with the same count of bytes.
OLD_TEXT = 'LABEL = "old label"\n'
NEW_TEXT = 'LABEL = "new label"\n'


def root_cases(expect: testing.Expect) -> None:
    """Check the root of each environment, and that assay.core.cache gives the same root as a Path."""
    with testing.environment_variable(cache_root.ROOT_VARIABLE, "/planted/root"):
        expect(
            "CRUCIBLE_CACHE_DIR names the root, and assay.core.cache gives it as a Path",
            cache_root.base_root() == "/planted/root" and cache.base_root() == Path("/planted/root"),
        )
    with testing.environment_variable(cache_root.ROOT_VARIABLE, cache_root.OFF):
        expect(
            "the value off turns each cache off in the two modules",
            cache_root.base_root() is None and cache.base_root() is None,
        )
    with (
        testing.environment_variable(cache_root.ROOT_VARIABLE, None),
        testing.environment_variable(cache_root.HOME_VARIABLE, "/planted/xdg"),
    ):
        expect(
            "with no CRUCIBLE_CACHE_DIR, the root is crucible in XDG_CACHE_HOME",
            cache_root.base_root() == "/planted/xdg/crucible"
            and cache_root.user_cache_home() == "/planted/xdg"
            and cache.user_cache_home() == Path("/planted/xdg"),
        )
    with (
        testing.environment_variable(cache_root.ROOT_VARIABLE, None),
        testing.environment_variable(cache_root.HOME_VARIABLE, None),
    ):
        home = os.path.expanduser("~")
        expect(
            "with neither variable, the root is ~/.cache/crucible",
            cache_root.base_root() == os.path.join(home, ".cache", "crucible")
            and cache.base_root() == Path(home) / ".cache" / "crucible",
        )
    expect(
        "a given environment names the root and the caches of the user, and the environment of the process does not",
        cache_root.base_root({"HOME": "/planted/home"}) == "/planted/home/.cache/crucible"
        and cache_root.base_root({cache_root.ROOT_VARIABLE: "/planted/given"}) == "/planted/given"
        and cache_root.base_root({cache_root.ROOT_VARIABLE: cache_root.OFF}) is None
        and cache_root.user_cache_home({cache_root.HOME_VARIABLE: "/planted/xdg"}) == "/planted/xdg",
    )


def label_of(master: str, source: Path, root: Path) -> str:
    """Import the planted module in a child after the preamble of a master, or of "-", and return its label.

    Raises:
        proc.ToolFailed: If the child cannot start
    """
    environment = proc.environment({cache_root.ROOT_VARIABLE: str(root)})
    words = [sys.executable, "-c", CHILD, master, str(source), str(root / cache.COMPILED_CACHE)]
    completed = proc.run(proc.Command(words, timeout_s=proc.TOOL_S, env=environment))
    return completed.stdout.decode("utf-8", errors="replace").strip() or completed.stderr.decode("utf-8", "replace")


def rewritten_label(master: str) -> tuple[str, str]:
    """Return the label of the planted module before and after a rewrite with the same size and the same time."""
    with tempfile.TemporaryDirectory(prefix="cache-compiled-") as work_text:
        source, root = Path(work_text) / "source", Path(work_text) / "root"
        source.mkdir()
        module = source / "planted_module.py"
        module.write_text(OLD_TEXT, encoding="utf-8")
        before = label_of(master, source, root)
        stamp = module.stat().st_mtime_ns
        module.write_text(NEW_TEXT, encoding="utf-8")
        os.utime(module, ns=(stamp, stamp))
        return before, label_of(master, source, root)


def compiled_cases(expect: testing.Expect) -> None:
    """Hold the key of the compiled cache: a source with new bytes, the same size and the same time compiles again."""
    plain = rewritten_label("-")
    expect(
        f"with the stamp of Python, a source with new bytes, the same size and the same time gives the old compiled "
        f"form: {plain}",
        plain == ("old label", "old label"),
    )
    for name in MASTERS:
        labels = rewritten_label(str(UTILS / "bin" / name))
        expect(
            f"after the preamble of {name}, such a source compiles again, because the stamp is the CRC-32 of the "
            f"bytes of the source: {labels}",
            labels == ("old label", "new label"),
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (root_cases, compiled_cases))
