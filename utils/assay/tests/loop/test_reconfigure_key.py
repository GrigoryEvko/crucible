"""The test of the key of the rule reconfigure-noop on the real tree (reconfigure_key() of assay.loop.gate).

`guard selftest tests.loop.test_reconfigure_key` runs the test.  The key
holds the inputs of the rule in this tree, and git gives the list of its
files.  So the read set of the test holds the HEAD of the tree, and each
landing runs the test again.  The case has a module of its own for that
reason: test_gate then reads no git data of the tree.  Exit 0 when the case
holds, else 1.
"""

import sys

from assay.core import paths, testing
from assay.loop import gate


def key_cases(expect: testing.Expect) -> None:
    """Hold the key of this tree: a digest, and the same digest for a second read."""
    key = gate.reconfigure_key(paths.REPO_ROOT)
    expect(
        f"the inputs of the rule of this tree give one key: {key}",
        len(key) == 64 and gate.reconfigure_key(paths.REPO_ROOT) == key,
    )


def main(argv: list[str]) -> int:
    """Run the case, and return 0 when it holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (key_cases,))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
