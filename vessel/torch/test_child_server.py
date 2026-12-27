#!/usr/bin/env python3
"""A forked child of child_server.py behaves as an interpreter of its own.

    words        a code and a script each get their arguments, their import path and the name __main__, and inspect
                 finds the source of a function of a code
    result       a child gives its exit code and its two texts, also after an error, a signal or a wrong exit
    end          a child runs its exit handlers, and it ends the objects of its main module
    state        a child has PyTorch and one thread, no module of the adapter, no input and no file of the server
    others       no child sees the state of another one, and the results keep the order of the commands
    time         a child that does not end in its time gives no result, and the others give theirs
    server       a server with more than one thread forks nothing and ends with an error
    parts        the parts of a test hold each case one time, and words that select no part end the test
"""

from __future__ import annotations

import json
import os
import signal
import subprocess
import sys
import tempfile
from collections.abc import Mapping
from pathlib import Path

from child_runner import CHILDREN_AT_ONCE, VESSEL_DIRECTORY, positions_of, run_children, words_of_code

WORDS = "import sys\nprint(__name__, sys.argv, repr(sys.path[0]), sys.modules['__main__'].__dict__ is globals())"

STATE = """
import os, sys
print("torch" in sys.modules, len(os.listdir("/proc/self/task")), repr(sys.stdin.read()))
print(sorted(name for name in sys.modules if "crucible" in name))
links = [os.readlink(path) for path in map("/proc/self/fd/{}".format, range(64)) if os.path.lexists(path)]
print(sum("memfd" in link or "pidfd" in link for link in links))
"""

END = """
import atexit

class Held:
    def __del__(self):
        print("the object ends")

held = Held()
atexit.register(print, "the handler runs")
"""

SOURCE = """
import inspect

def named():
    return 5

print(inspect.getsource(named), end="")
"""

SHARED = """
import torch
print(getattr(torch, "mark_of_a_case", "no mark"))
torch.mark_of_a_case = "a mark"
"""

# Each code with the exit code, the text and the end of the error text of its child.
RESULTS: Mapping[str, tuple[int, str, str]] = {
    WORDS: (0, f"__main__ ['-c', '{VESSEL_DIRECTORY}'] '' True\n", ""),
    # The two files are the outputs of the child itself.
    STATE: (0, "True 1 ''\n[]\n2\n", ""),
    END: (0, "the handler runs\nthe object ends\n", ""),
    SOURCE: (0, "def named():\n    return 5\n", ""),
    "import sys\nprint('text')\nsys.exit(3)": (3, "text\n", ""),
    "raise ValueError('a wrong value')": (1, "", "ValueError: a wrong value\n"),
    "import os\nos.kill(os.getpid(), 11)": (-signal.SIGSEGV, "", ""),
    "annotated: undefined = 1": (0, "", ""),
}


def problems_of_results() -> list[str]:
    """Run each code of RESULTS and one that changes PyTorch, some times, and compare the results in their order."""
    codes = [*RESULTS, *[SHARED] * CHILDREN_AT_ONCE]
    wanted = [*RESULTS.values(), *[(0, "no mark\n", "")] * CHILDREN_AT_ONCE]
    problems: list[str] = []
    for code, (status, out, err), child in zip(codes, wanted, run_children(map(words_of_code, codes)), strict=True):
        if child is None or (child.returncode, child.stdout) != (status, out) or not child.stderr.endswith(err):
            problems.append(f"the child of {code!r} gives {child}, and the test wants {(status, out, err)}")
    return problems


def problems_of_script() -> list[str]:
    """Run a script with one argument, which imports a module of its own folder."""
    with tempfile.TemporaryDirectory(prefix="child-server-") as folder:
        script = Path(folder, "script.py")
        script.write_text("import beside\n" + WORDS + "\nprint(__file__, beside.value)\n", encoding="utf-8")
        Path(folder, "beside.py").write_text("value = 5\n", encoding="utf-8")
        (child,) = run_children([[str(script), "a case"]])
        wanted = f"__main__ ['{script}', 'a case'] '{folder}' True\n{script} 5\n"
    is_right = child is not None and (child.returncode, child.stdout) == (0, wanted)
    return [] if is_right else [f"the script gives {child}, and the test wants {wanted!r}"]


def problems_of_time() -> list[str]:
    """Run a child that never ends and has no time beside one that ends and has much, so no load changes a result."""
    late, quick = run_children(map(words_of_code, ("import signal\nsignal.pause()", "print('text')")), {0: 0.0})
    is_right = late is None and quick is not None and quick.stdout == "text\n"
    return [] if is_right else [f"a child with no end gives {late}, and the other one gives {quick}"]


def problems_of_server() -> list[str]:
    """Start a server whose OpenBLAS starts four threads."""
    request = json.dumps({"commands": [words_of_code("print('text')")], "seconds": [60.0]})
    server = subprocess.run([sys.executable, "-E", "-B", str(VESSEL_DIRECTORY / "child_server.py")], input=request,
                            env={**os.environ, "OPENBLAS_NUM_THREADS": "4"}, capture_output=True, text=True, check=False)
    is_right = server.returncode == 1 and "a fork needs one" in server.stderr and not server.stdout
    return [] if is_right else [f"a server with four threads gives {server}"]


def problems_of_parts() -> list[str]:
    """Compare the positions of all parts with those of a run with no part, and give some wrong words."""
    problems: list[str] = []
    for count, parts in ((130, 4), (5, 5), (1, 1)):
        held = [position for part in range(parts) for position in positions_of(count, ("--part", f"{part}/{parts}"))]
        if sorted(held) != list(positions_of(count, ())) or len(held) != count:
            problems.append(f"the {parts} parts of {count} cases hold {held}")
    for words in (("--part",), ("--part", "4/4"), ("--part", "0/6"), ("--part", "1"), ("0/4",), ("--other", "0/4")):
        try:
            problems.append(f"the words {words} select {positions_of(5, words)}")
        except SystemExit:
            pass
    return problems


def main() -> int:
    """Run each check and report."""
    problems = [*problems_of_results(), *problems_of_script(), *problems_of_time(), *problems_of_server(),
                *problems_of_parts()]
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_child_server: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
