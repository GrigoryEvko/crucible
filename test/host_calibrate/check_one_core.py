"""Run bench_host_calibrate on one CPU, as on a claim of one core, and check the profile that it writes.

usage: check_one_core.py PROGRAM

The run
    The driver sets the affinity of its process to the last CPU that it may
    run on, so the calibration starts with one CPU, as `loop bench` starts it
    on a claim of one core.  On a host of more than one die, that CPU is
    outside the first die.  The program gets a temporary directory as its
    first argument, so it writes its profile there and not into the profiles
    of the user (bench/bench_host_calibrate.cpp).

The check
    The run must end with the status 0, and the directory must hold one
    profile.  Each bandwidth line of the profile must state one thread
    (fixy/os/HostProfile.h, the file), because the run has one CPU for each
    scope.

Exit status: 0 when the check holds, 1 when it fails, 2 on a usage error.
"""

import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

# The longest run, in seconds.  The three scopes stream 1 GiB each.
RUN_LIMIT_S = 600
# The bandwidth line of a profile: its scope and the count of its threads.
BANDWIDTH_LINE = re.compile(r"^bandwidth (core|die|node) (\d+) ", re.MULTILINE)
# The count of the threads of each scope that a run on one CPU states.
ONE_CPU_COUNTS = {"core": "1", "die": "1", "node": "1"}


def say(text: str) -> None:
    """Print one line of the driver to the error stream."""
    print(f"check_one_core: {text}", file=sys.stderr)


def counts_of(text: str) -> dict[str, str]:
    """Return the count of the threads of each bandwidth line of a profile, by its scope."""
    return {scope: count for scope, count in BANDWIDTH_LINE.findall(text)}


def check_run(program: str, directory: Path) -> bool:
    """Run the calibration on one CPU with the directory, and tell if its exit and its profile hold the check."""
    cpu = max(os.sched_getaffinity(0))
    os.sched_setaffinity(0, {cpu})
    done = subprocess.run([program, str(directory)], capture_output=True, text=True, timeout=RUN_LIMIT_S, check=False)
    if done.returncode != 0:
        say(f"the calibration on cpu{cpu} ended with the status {done.returncode}:")
        for line in (done.stdout + done.stderr).splitlines()[-20:]:
            say(f"  {line}")
        return False
    profiles = sorted(path for path in directory.iterdir() if path.is_file())
    if len(profiles) != 1:
        say(f"the directory holds {len(profiles)} files, and one profile was expected")
        return False
    counts = counts_of(profiles[0].read_text(encoding="utf-8"))
    if counts != ONE_CPU_COUNTS:
        say(f"the profile of the run on cpu{cpu} states the counts {counts}, and {ONE_CPU_COUNTS} were expected")
        return False
    say(f"the calibration on cpu{cpu} measured one thread for each scope")
    return True


def main(argv: list[str]) -> int:
    """Run the check of the program of the arguments, and give the exit status."""
    if len(argv) != 2:
        say("usage: check_one_core.py PROGRAM")
        return 2
    with tempfile.TemporaryDirectory(prefix="crucible-calibrate-") as directory:
        return 0 if check_run(argv[1], Path(directory)) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
