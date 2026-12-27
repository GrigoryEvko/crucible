"""The test of the workers of the engine tsast (assay.guard.engines.tsast.runner).

`guard selftest tests.guard.engines.tsast.test_runner` runs the test.  Each case writes one line.  Exit 0 when each
case holds, else 1.

The cases plant a repository of a few files, one of which does not parse.  They compare from_trees() with trees(),
which reads the same files in one process.  The witness of each rule holds the findings of the rule.
"""

import os
import subprocess
import tempfile
from collections.abc import Sequence
from pathlib import Path

from assay.core import jobserver, testing
from assay.guard.engines.tsast import runner
from assay.readers import tsast

SOURCES = {
    "include/first.h": "int first();\n",
    "src/broken.cpp": "int broken( {\n",
    "src/long.cpp": "int before;\n" * 200,
    "src/second.cpp": "int second() { return 2; }\n",
}


def squares(numbers: Sequence[int]) -> list[tuple[int, int]]:
    """Return the square of each number, and the process that did the work."""
    return [(number * number, os.getpid()) for number in numbers]


def batch_cases(expect: testing.Expect) -> None:
    """Hold in_batches(): the sequence of the results, the balance of the batches, and a batch that fails."""
    for count in (0, 1, 2, runner.BATCHES, 3 * runner.BATCHES + 1):
        with testing.certain_fork():
            done = runner.in_batches(range(count), lambda number: -number, squares)
        expect(
            f"{count} items give their results in sequence",
            [square for square, _ in done] == [number * number for number in range(count)],
        )
    processes = {process for _, process in done}
    expect("each batch runs in a child", len(processes) == runner.BATCHES and os.getpid() not in processes)
    sizes = range(1, 4 * runner.BATCHES + 1)
    with testing.certain_fork():
        batches = runner.in_batches(sizes, lambda size: size, lambda batch: [sum(batch)] * len(batch))
    expect("the largest batch has less than twice the size of the smallest one", max(batches) < 2 * min(batches))

    def fails(batch: list[int]) -> list[int]:
        """Raise an exception for one of the items."""
        if 3 in batch:
            raise ValueError("a planted error")
        return batch

    problem = ""
    try:
        with testing.certain_fork():
            runner.in_batches(range(5), lambda _: 1, fails)
    except jobserver.ChildFailed as failed:
        problem = str(failed)
    expect("a batch that fails gives its error, and no results", "a planted error" in problem)


def tree_cases(expect: testing.Expect) -> None:
    """Hold from_trees(): the results and the parse errors of trees(), with and without kept trees."""
    with tempfile.TemporaryDirectory(prefix="tsast-runner-") as folder:
        root = Path(folder)
        for name, text in SOURCES.items():
            (root / name).parent.mkdir(exist_ok=True)
            (root / name).write_text(text, encoding="utf-8")
        subprocess.run(["git", "init", "-q", folder], check=True)
        paths = list(SOURCES)

        def facts(tree: tsast.Tree) -> tuple[str, int]:
            """Return the path of a tree and the count of its declarations."""
            return tree.path.as_posix(), sum(1 for _ in tree.find("declaration", "function_definition"))

        for keeps in (False, True):
            alone, shared = (runner.TsastContext(root, keep=keeps) for _ in range(2))
            wanted = [facts(tree) for tree in alone.trees(paths)]
            with testing.certain_fork():
                found = shared.from_trees(paths, facts)
                again = shared.from_trees(paths[::-1], facts)
            kept = "with kept trees" if keeps else "with no kept trees"
            expect(
                f"each file that parses gives its result in the sequence of the paths, {kept}: {found}",
                found == wanted and again == wanted[::-1] and [path for path, _ in found] == [paths[0], *paths[2:]],
            )
            expect(
                f"a file that does not parse is an error of the rule, {kept}",
                list(shared.broken) == ["src/broken.cpp"] and shared.broken == alone.broken,
            )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (batch_cases, tree_cases))
