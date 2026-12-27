"""The server that forks the children of a test of the adapter (run_children() of child_runner).

The server reads one JSON object from its standard input: the words of each child, and the most seconds of each one.  It
imports PyTorch one time and forks at most CHILDREN_AT_ONCE children at one time.  At the end it writes one JSON list:
the exit code and the two texts of each child, or null for a child that did not end in time.

Threads
    A fork copies only the thread that calls it, and a lock that another thread holds then stays locked in the child.
    So the server has one thread, and it ends with an error when the import started more.  The OpenBLAS of numpy starts
    a thread for each CPU, unless OPENBLAS_NUM_THREADS is 1.

State of a child
    A child gets PyTorch from the server and nothing of Crucible: it imports the adapter itself.  It leaves the loop of
    the server and runs its words at the top of this file as `__main__`.  Its interpreter then ends as each one does,
    with the exit handlers, the end of the modules and the static objects of each library.  A session that does not
    close well still fails its case.
"""

from __future__ import annotations

import gc
import json
import linecache
import os
import select
import signal
import sys
import time
import types
from collections.abc import Sequence
from typing import NamedTuple

from child_runner import CHILDREN_AT_ONCE


class Child(NamedTuple):
    """A child that runs: its place in the list, its process, the files of its two texts, and the end of its time."""

    index: int
    pid: int
    out: int
    err: int
    deadline: float


def fork_child(index: int, seconds: float, running: dict[int, Child]) -> Child | None:
    """Fork the child of a place in the list.  Return the child in the server, and None in the child itself.

    The child keeps no file of the server and none of the other children.
    """
    out, err = os.memfd_create("out"), os.memfd_create("err")
    pid = os.fork()
    if pid != 0:
        return Child(index, pid, out, err, time.monotonic() + seconds)
    empty = os.open(os.devnull, os.O_RDONLY)
    for source, target in ((empty, 0), (out, 1), (err, 2)):
        os.dup2(source, target)
    others = [number for watch, child in running.items() for number in (watch, child.out, child.err)]
    for number in (empty, out, err, *others):
        os.close(number)
    return None


def text_of(number: int) -> str:
    """Return the text of an output file, and close the file."""
    with open(number, "rb") as handle:
        handle.seek(0)
        return handle.read().decode("utf-8", "backslashreplace")


def serve(commands: Sequence[Sequence[str]], seconds: Sequence[float]) -> Sequence[str] | None:
    """Run each child and write the results.  Return the words of a child in that child, and None in the server."""
    results: list[tuple[int, str, str] | None] = [None] * len(commands)
    # Each child by its process descriptor, which poll() can wait for.
    running: dict[int, Child] = {}
    started = 0
    while started < len(commands) or running:
        while started < len(commands) and len(running) < CHILDREN_AT_ONCE:
            child = fork_child(started, seconds[started], running)
            if child is None:
                return commands[started]
            running[os.pidfd_open(child.pid)] = child
            started += 1
        poll = select.poll()
        for watch in running:
            poll.register(watch, select.POLLIN)
        first_deadline = min(child.deadline for child in running.values())
        ended = {watch for watch, _ in poll.poll(max(0.0, first_deadline - time.monotonic()) * 1000)}
        for watch, child in list(running.items()):
            is_late = watch not in ended and time.monotonic() >= child.deadline
            if watch not in ended and not is_late:
                continue
            if is_late:
                os.kill(child.pid, signal.SIGKILL)
            _, status = os.waitpid(child.pid, 0)
            texts = text_of(child.out), text_of(child.err)
            if not is_late:
                results[child.index] = (os.waitstatus_to_exitcode(status), *texts)
            os.close(watch)
            del running[watch]
    json.dump(results, sys.stdout)
    return None


def run_words(words: Sequence[str]) -> None:
    """Run the words of an interpreter as its main module: `-c` with a code, or the path of a script, and arguments."""
    main = types.ModuleType("__main__")
    sys.modules["__main__"] = main
    if words[0] == "-c":
        name, code, folder = "<string>", words[1].encode("utf-8"), ""
        sys.argv = ["-c", *words[2:]]
    else:
        name, folder = words[0], os.path.dirname(words[0])
        main.__file__ = name
        with open(name, "rb") as handle:
            code = handle.read()
        sys.argv = list(words)
    sys.path[0] = folder
    compiled = compile(code, name, "exec", dont_inherit=True)
    if words[0] == "-c":
        # The interpreter does the same for its -c, so inspect finds the source of a function of the code.
        linecache._register_code(compiled, words[1], name)  # type: ignore[attr-defined]  # noqa: SLF001
    exec(compiled, main.__dict__)  # noqa: S102


def start_server() -> Sequence[str] | None:
    """Read the request, import PyTorch, and run the children (serve()).

    The garbage collector of a child leaves the objects of the server alone (gc.freeze()).  It would write to each of
    them, and each first write to a page of the server copies that page.

    Raises:
        SystemExit: If the server has more than one thread after the import
    """
    request = json.load(sys.stdin)
    import torch  # noqa: F401

    threads = len(os.listdir("/proc/self/task"))
    if threads != 1:
        sys.exit(f"the server of the children has {threads} threads after the import of PyTorch, and a fork needs one")
    gc.collect()
    gc.freeze()
    return serve(request["commands"], request["seconds"])


if __name__ == "__main__":
    own_words = start_server()
    if own_words is not None:
        run_words(own_words)
