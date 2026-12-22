"""Run one part of the model form of the check of the order, and keep its result while no input of it changes.

usage: prove_order.py SOURCE_ROOT PROVER LIBRARY TABLE MODEL LEVEL TYPE FIRST LAST
       prove_order.py SOURCE_ROOT PROVER LIBRARY TABLE MODEL LEVEL control
       prove_order.py SOURCE_ROOT --self-test

Run
    PROVER is order_prover (prove_order.cpp).  It steps the kernels FIRST to LAST of LIBRARY in the model of x86-64,
    and it ends with the status 0 when each one has its stated order.  TABLE is the instruction table of LIBRARY.  MODEL
    is the archive of the model that PROVER links.

    The prover keeps each address of its process out of the numbers of the terms.  So a random address changes some
    numbers, and at a rare address the library takes each pattern of a NaN.  This script turns the randomization of
    the addresses off for the prover (personality(2)), and each run of one build then does the same steps.

Kept result
    The proof reads no input other than the files and the words of its command.  So a proof that passed stays right
    while they stay the same, and a landing that changes no kernel does no proof.  The key of a result is the SHA-256
    of these parts:
      - this script, and the words LEVEL, TYPE, FIRST and LAST
      - the bytes of the prover, of the library of kernels, of its table and of the model
      - the sources of the stated orders and of the cases (STATED).  The prover holds their code too, and their own
        place in the key keeps the rule when a build does not make the prover again
    The cache order-proof of assay.core.cache holds one small file for each key.  Only a run with the status 0 writes
    it.  A refused kernel, a wrong order, a signal and a stop at the time limit keep nothing, so the next run does the
    proof again.  With CRUCIBLE_CACHE_DIR=off, each run does the proof.

Exit status: 0 when the proof passes or its result is kept, 1 when it fails, 2 on a usage error.
"""

from __future__ import annotations

import ctypes
import hashlib
import sys
import tempfile
from dataclasses import dataclass, replace
from pathlib import Path

CACHE = "order-proof"
SELF_TEST_FLAG = "--self-test"
# The files of the stated orders and of the cases, in the directory of this script.
STATED = ("stated_order.h", "order_cases.h", "order_cases.cpp", "kernel_call.h", "controls.h")
# The time limit of one part, in seconds.  A part takes some seconds on a loaded host.
TIME_LIMIT_S = 120.0
ADDR_NO_RANDOMIZE = 0x0040000


def say(text: str) -> None:
    """Print one line of the check."""
    print(f"order_proof: {text}")


def key_of(files: list[Path], words: list[str]) -> str:
    """Return the key of a result: the SHA-256 of the words, and of the name, the size and the bytes of each file.

    Complexity: linear in the bytes of the files.
    """
    digest = hashlib.sha256()
    for word in words:
        digest.update(f"{len(word)} {word}\n".encode())
    for path in files:
        data = path.read_bytes()
        digest.update(f"{path.name} {len(data)}\n".encode())
        digest.update(data)
    return digest.hexdigest()


def fix_addresses() -> None:
    """Turn off the randomization of the addresses for each program that this process starts.

    Raises:
        OSError: If the kernel refuses the call
    """
    library = ctypes.CDLL(None, use_errno=True)
    if library.personality(ctypes.c_ulong(ADDR_NO_RANDOMIZE)) == -1:
        raise OSError(ctypes.get_errno(), "personality(ADDR_NO_RANDOMIZE) fails")


@dataclass(frozen=True, slots=True)
class Proof:
    """The files of one part of the model form, the words of the part, and the time limit of the prover."""

    prover: Path
    library: Path
    table: Path
    model: Path
    stated: tuple[Path, ...]
    part: tuple[str, ...]
    time_limit_s: float = TIME_LIMIT_S

    def key(self) -> str:
        """Return the key of the result (the kept result)."""
        files = [Path(__file__).resolve(), self.prover, self.library, self.table, self.model, *self.stated]
        return key_of(files, list(self.part))

    def passes(self) -> bool:
        """Run the prover, with its output on the output of this process, and tell whether its status is 0."""
        from assay.core import proc

        words = [str(self.prover), str(self.library), str(self.table), *self.part]
        try:
            completed = proc.run(
                proc.Command(words, timeout_s=self.time_limit_s, stdout=proc.Output.INHERIT, stderr=proc.Output.INHERIT)
            )
        except proc.ToolFailed as problem:
            say(f"the prover does not end: {problem}")
            return False
        return completed.exit == 0


def run_part(proof: Proof) -> int:
    """Take the kept result of a part, or run the prover and keep its result.

    Returns:
        0 when the proof passes or its result is kept, else 1
    """
    from assay.core import cache

    shown = " ".join(proof.part)
    key = proof.key()
    directory = cache.cache_root(CACHE)
    entry = None if directory is None else directory / key[:2] / key
    if entry is not None and entry.is_file():
        cache.mark_used(entry, entry.stat().st_mtime)
        say(f"{shown}: no input changed since the proof {key[:16]}")
        return 0
    if not proof.passes():
        say(f"{shown}: the proof fails, and nothing is kept")
        return 1
    if entry is None or directory is None:
        say(f"{shown}: proved, and the caches are off")
        return 0
    cache.write_atomic(entry, f"{proof.library.name} {shown}\n".encode())
    cache.hold_bound(directory, cache.LIMITS[CACHE])
    say(f"{shown}: proved, and the result {key[:16]} is kept")
    return 0


# The stand-in for the prover in the self-test.  It notes its run in the file runs beside it, and it does the word of
# the file verdict: a status, a signal, or a sleep past the time limit.
STAND_IN = """#!/bin/sh
here=$(dirname "$0")
echo run >> "$here/runs"
read -r word value < "$here/verdict"
case $word in
    exit) exit "$value" ;;
    signal) kill -s "$value" $$ ;;
    sleep) exec sleep "$value" ;;
esac
"""


def self_test() -> int:
    """Run a stand-in for the prover, and check which runs give a kept result and which changes ask for a new run."""
    from assay.core import cache

    failures = 0
    with cache.scratch_root(), tempfile.TemporaryDirectory(prefix="order-proof-") as scratch:
        work = Path(scratch)
        files = {name: work / name for name in ("prover", "library", "table", "model", "orders", "cases")}
        for name, path in files.items():
            path.write_text(f"{name}\n", encoding="utf-8")
        files["prover"].write_text(STAND_IN, encoding="utf-8")
        files["prover"].chmod(0o755)
        proof = Proof(
            files["prover"],
            files["library"],
            files["table"],
            files["model"],
            (files["orders"], files["cases"]),
            ("v3", "float", "0", "6"),
            time_limit_s=2.0,
        )

        def expect(what: str, verdict: str, status: int, has_run: bool, taken: Proof = proof) -> None:
            """Run the part one time, and note a failure when its status or its run of the prover is different."""
            nonlocal failures
            runs = work / "runs"
            runs.unlink(missing_ok=True)
            (work / "verdict").write_text(f"{verdict}\n", encoding="utf-8")
            found = run_part(taken)
            if found != status or runs.exists() != has_run:
                failures += 1
                say(
                    f"FAILED: {what}: the status is {found}, and the prover {'ran' if runs.exists() else 'did not run'}"
                )

        expect("a refused kernel fails", "exit 1", 1, True)
        expect("a refused kernel keeps nothing, so the prover runs again", "exit 1", 1, True)
        expect("a run that a signal ends keeps nothing", "signal ABRT", 1, True)
        expect("a run past its time limit keeps nothing", "sleep 60", 1, True)
        expect("the first proof runs the prover", "exit 0", 0, True)
        expect("a kept result needs no run", "exit 1", 0, False)
        for name in ("library", "table", "model", "orders", "cases"):
            files[name].write_text(f"{name} changed\n", encoding="utf-8")
            expect(f"a change of the {name} asks for a new run", "exit 1", 1, True)
            files[name].write_text(f"{name}\n", encoding="utf-8")
            expect(f"the first bytes of the {name} have their kept result", "exit 1", 0, False)
        expect(
            "a different part asks for a new run", "exit 1", 1, True, replace(proof, part=("v3", "float", "7", "11"))
        )
        files["prover"].write_text(STAND_IN + "# changed\n", encoding="utf-8")
        expect("a change of the prover asks for a new run", "exit 1", 1, True)
    say("the self-test " + (f"has {failures} failure(s)" if failures else "passes"))
    return 1 if failures else 0


def main(arguments: list[str]) -> int:
    """Run one part of the model form, or the self-test.

    Args:
        arguments: The words after the name of the script

    Returns:
        The exit status (the docstring of the module)
    """
    is_self_test = arguments[1:] == [SELF_TEST_FLAG]
    if not is_self_test and len(arguments) not in (7, 9):
        print("\n".join((__doc__ or "").splitlines()[2:5]), file=sys.stderr)
        return 2
    sys.path.insert(0, str(Path(arguments[0]).resolve() / "utils"))
    if is_self_test:
        return self_test()
    prover, library, table, model = (Path(word).resolve() for word in arguments[1:5])
    stated = tuple(Path(__file__).resolve().parent / name for name in STATED)
    try:
        fix_addresses()
    except OSError as problem:
        say(f"the kernel does not turn the randomization of the addresses off, as in some containers: {problem}")
        return 1
    return run_part(Proof(prover, library, table, model, stated, tuple(arguments[5:])))


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
