"""Test `loop step`, the launcher in front of each compile and each link of the tree.

`guard selftest tests.loop.test_step [--cxx COMPILER]` runs the test.  Each
case runs the launcher as CMake runs it, in a temporary directory that
holds a build-kind.txt, as the top directory of a build does.  The
command is a planted compiler (a Python script that writes an object), a
planted ccache (a Python script that writes a stats log as ccache 4 does) or
a planted linker.  A planted registry and a directory of ledgers of the test
set the limits and the admitted outputs.  A case examines the status, the
output and the record of the launcher.  Each case runs with no
GITHUB_ACTIONS, except the cases that set it to "true": on a CI runner, a
step past its CPU limit runs to its end with a warning, and a compile above
the memory limit still fails.  The CPU limit of a step is
COMPILE_CPU_LIMIT_S or LINK_CPU_LIMIT_S of the launcher, and no registry row
gives it.  A case of a lower hard limit gives the launcher a hard
RLIMIT_CPU of PLANTED_HARD_LIMIT_S, below each limit of a step.  The planted
tool reports the limit that it got, and a measurement under that limit holds
it.  No process comes near that limit.  A case of a step that a CPU limit
stops gives a limit of STOPPED_LIMIT_S only to the process that runs away,
so the launcher and the planted tool never share it.  The launcher reads
the signal of that process from the message of the tool, and its line
says that its own limit cannot explain the time.  The cases of a
step over its limit call judge() of the launcher with a planted
measurement, and so do the cases of each arm of the line of a failed
step.  Planted text holds the two messages of GCC that name the signal of
a child of the driver.  The cases that read the instruction
counts of a compile record expect them when this host gives an exact counter
(utils/assay/core/meter.py, the instruction count), and no count with
CRUCIBLE_COUNT_INSTRUCTIONS=0.  The planted ccache is a file named ccache.
On a miss it runs a preprocessor run, and then the compiler run behind the
words of CCACHE_PREFIX, as ccache 4 does.  A miss keeps a copy of the object,
and a hit gives that copy.  The cases of the cost store (assay.core.cost_store)
then see the bytes of the miss.  Each bench has a root of the caches of its
own.  The planted ccache can end on SIGINT after it keeps the copy.  The
entry of the compiler meter must then give the next hit its cost.  A hit
with no entry must compile again when the host gives a counter.  A hit of
the object of a rejected compile must get the verdict of that compile,
also on a host with no counter, because the store keeps the cost of a
rejected compile.  The compiler meter must also write the entry of a run
above the memory limit.

With `--cxx`, two more cases use the real compiler.  One compiles and links.
The other compiles a constant evaluation that runs away.  The option
-wrapper of GCC gives the compiler proper a RLIMIT_CPU of STOPPED_LIMIT_S,
and the driver and the launcher run with no such limit.  The compile must
end at the CPU limit with status 1, as the GCC driver reports a compiler
that SIGKILL stopped, and the launcher must read that signal from the
message of the driver.  A case at a CPU limit judges no wall time,
because the wall time increases with the load of the host.  The exact CPU
time of the record can be lower than the limit at a high load (the CPU
limit of assay.core.meter), so the cases of the judge also take two
planted CPU times of such compiles.
The time limit of each launch is the guard against a step that does not
end.  When ccache is on
PATH, a case compiles a source that
includes <vector> directly, through the real ccache with CCACHE_DISABLE, and
through the real ccache with a cache directory of its own.  The three counts
of the compiler run must agree within COUNT_TOLERANCE.  A cold cache must
give a built record, and a warm cache a hit.  Without ccache that part is
skipped, because a build without ccache never gives a hit.

The cases form groups, and each group runs in a temporary directory of its
own, at the same time as the other groups.  The cases at a CPU limit take
about one second each, so the groups let them run at the same time.  The
verdicts print in the order of the groups.

The exit code is 0 when each case passes, and 1 when a case fails.
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import signal
import sys
import tempfile
import time
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from assay.core import cache_root, cost_store, proc
from assay.core import meter as cost_meter
from assay.core import record as cost_record
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core.paths import LOOP
from assay.loop import step as step_meter

# The launcher as CMake starts it: the master loop with the subcommand step.
LAUNCHER = (str(LOOP), "step")
KIND = "test-kind"
# The time limit of one run of the launcher, also of the case that interrupts it, in seconds.  It is the guard against
# a step that does not end.  A case at a CPU limit judges no wall time, because the wall time increases with the load
# of the host.  The compile of SPIN_SOURCE with no CPU limit runs for minutes, far past this limit.
LAUNCH_TIMEOUT_S = 60.0
# The text that the planted tool and the GCC driver write for a child that a signal ended, such as the SIGKILL of
# RLIMIT_CPU.
KILLED_TEXT = b"Killed signal terminated program"
# The exact CPU times of two compiles that RLIMIT_CPU of 1 s stopped on the build host at a load of 210 (the CPU limit
# of assay.core.meter).
STOPPED_CPU_S = (0.844, 0.947)
# The time limit of a run of the program that the real compiler links, in seconds.
PROGRAM_TIMEOUT_S = 30.0
# The planted hard RLIMIT_CPU of the launcher in the cases of a lower hard limit, in seconds.  It is below the CPU
# limit of each step, so the launcher must keep it.  No process of a case comes near it, so it stops no process.  A
# hard limit that the launcher can reach binds each process of the case, the launcher and the planted tool too.  The
# memory pressure of the host can charge their start with system time, and the limit then stops them in place of the
# process that runs away.
PLANTED_HARD_LIMIT_S = min(step_meter.COMPILE_CPU_LIMIT_S, step_meter.LINK_CPU_LIMIT_S) - 1
# The CPU limit of the one process that runs away in a case of a stopped step, in seconds.  The planted tool and the
# wrapper of the real compiler give it only to that process, so no other process of the case shares it.
STOPPED_LIMIT_S = 1

PLANTED_TOOL = """\
import os, resource, signal, subprocess, sys, time
signal.signal(signal.SIGINT, signal.SIG_DFL)
mode = os.environ.get("PLANTED_MODE", "ok")
out = sys.argv[sys.argv.index("-o") + 1]
if mode == "sleep":
    open(out + ".started", "w").close()
    time.sleep(30)
if mode == "workkill":
    sum(range(20000000))
    os.kill(os.getpid(), signal.SIGKILL)
if mode == "limit":
    soft, hard = resource.getrlimit(resource.RLIMIT_CPU)
    sys.stdout.write(f"tool cpu limit {soft} {hard}\\n")
if mode == "heap":
    sys.stdout.write(f"tool heap {os.environ.get('GLIBC_TUNABLES')}\\n")
if mode == "spin":
    spin = "import time\\nstop = time.process_time() + 20\\nwhile time.process_time() < stop:\\n    pass\\n"
    def limit_spinner():
        resource.setrlimit(resource.RLIMIT_CPU, (@STOPPED@, @STOPPED@))
    if subprocess.call([sys.executable, "-c", spin], preexec_fn=limit_spinner) < 0:
        sys.stderr.write("tool: fatal error: Killed signal terminated program spinner\\n")
        sys.exit(1)
sys.stdout.write("tool stdout\\n")
sys.stderr.write("tool stderr\\n")
sys.stdout.flush()
sys.stderr.flush()
if mode == "term":
    os.kill(os.getpid(), signal.SIGTERM)
if mode == "fail":
    sys.exit(1)
with open(out, "wb") as handle:
    handle.write(b"object" * 10)
"""

# A planted ccache.  As ccache 4 does, a miss runs a preprocessor run with no prefix, and then the compiler run with
# the words of CCACHE_PREFIX in front of it.  A miss keeps a copy of the object in OBJECT.planted-cache, or in the file
# of PLANTED_STORED, and a hit gives that copy.  A hit with no copy gives an object that no miss made.  With
# CCACHE_RECACHE=1, each call is a miss, as in ccache.  With PLANTED_DIES=1, a miss ends on SIGINT after it keeps the
# copy, as ccache does when an interrupt comes after its store.  With PLANTED_TWICE=1, a miss first runs the compiler
# in the mode workkill, which works and then ends on SIGKILL, and then runs it again, as ccache runs the compiler again
# after a run that failed.  With PLANTED_STALE, a list of files with os.pathsep, a miss adds a full count to each file
# before its compiler run, as a meter of an earlier step that a stop of the build left running does.
PLANTED_CCACHE = """\
import os, shutil, signal, subprocess, sys
log = os.environ["CCACHE_STATSLOG"]
out = sys.argv[sys.argv.index("-o") + 1]
stored = os.environ.get("PLANTED_STORED") or out + ".planted-cache"
recache = os.environ.get("CCACHE_RECACHE") == "1"
if os.environ.get("PLANTED_HIT") == "1" and not recache:
    with open(log, "a") as handle:
        handle.write("# source.cpp\\ndirect_cache_hit\\nlocal_storage_hit\\n")
    if os.path.exists(stored):
        shutil.copyfile(stored, out)
    else:
        with open(out, "wb") as handle:
            handle.write(b"cached object")
    sys.exit(0)
with open(log, "a") as handle:
    handle.write("# source.cpp\\nrecache\\n" if recache else "# source.cpp\\ncache_miss\\ndirect_cache_miss\\n")
subprocess.call([sys.executable, "-c", "sum(range(300000))"])
prefix = os.environ.get("CCACHE_PREFIX", "").split()
for stale in filter(None, os.environ.get("PLANTED_STALE", "").split(os.pathsep)):
    with open(stale, "a") as handle:
        handle.write("900000000000 0\\n")
if os.environ.get("PLANTED_TWICE") == "1":
    subprocess.call([*prefix, *sys.argv[1:]], env=dict(os.environ, PLANTED_MODE="workkill"))
status = subprocess.call([*prefix, *sys.argv[1:]])
if status == 0:
    shutil.copyfile(out, stored)
    if os.environ.get("PLANTED_DIES") == "1":
        signal.signal(signal.SIGINT, signal.SIG_DFL)
        os.kill(os.getpid(), signal.SIGINT)
sys.exit(status)
"""

# A planted environment with a hard CPU limit.  The program sets RLIMIT_CPU to the seconds of its first argument.
# Then it replaces itself with the command of its other arguments (os.execv).  limit_cpu() of meter.py keeps a lower
# hard limit, and the launcher then gives a compile that limit and not COMPILE_CPU_LIMIT_S.
HARD_LIMIT = """\
import os, resource, sys
seconds = int(sys.argv[1])
resource.setrlimit(resource.RLIMIT_CPU, (seconds, seconds))
os.execv(sys.argv[2], sys.argv[2:])
"""

# The wrapper of each program that the real GCC driver starts (the option -wrapper of GCC).  It gives the program a CPU
# limit of STOPPED_LIMIT_S, with the soft limit equal to the hard limit as limit_cpu() of meter.py gives it, and then it
# replaces itself with the program.  So the compiler proper ends on SIGKILL, and the driver and the launcher run with no
# such limit.
LIMIT_WRAPPER = """\
import os, resource, sys
resource.setrlimit(resource.RLIMIT_CPU, (@STOPPED@, @STOPPED@))
os.execv(sys.argv[1], sys.argv[1:])
"""

# The measurement of a command under the planted hard limit.  The program measures a command that ends at once, with a
# CPU limit of the step above the planted hard limit, and prints the limit that the measurement holds.
MEASURE_LIMIT = """\
import sys
sys.dont_write_bytecode = True
sys.path.insert(0, sys.argv[1])
from assay.core import meter
run = meter.measure([sys.executable, "-S", "-c", "pass"], cpu_limit_s=float(sys.argv[2]))
print(f"measured limit {run.cpu_limit_s}")
"""

# A constant evaluation that takes minutes, so a compile of it reaches each CPU limit of the test.
SPIN_SOURCE = """\
constexpr unsigned long spin(unsigned long count) {
    unsigned long total = 0;
    for (unsigned long index = 0; index < count; ++index) {
        total += index * index;
    }
    return total;
}
constexpr unsigned long spun = spin(2000000000UL);
int main() { return static_cast<int>(spun & 1); }
"""
SPIN_FLAGS = ("-fconstexpr-loop-limit=2147483647", "-fconstexpr-ops-limit=1000000000000")

# A source whose preprocessor run is a real part of the step, as in a unit of the tree.
HEADER_SOURCE = """\
#include <vector>
int main() {
    std::vector<int> values(3);
    return static_cast<int>(values.size()) - 3;
}
"""
# Two compiles of one source differ by less than this part of their count, also when one runs through ccache.
COUNT_TOLERANCE = 0.005


def planted_registry(*rules: tuple[str, float | dict[str, float], str]) -> str:
    """Return the text of a planted registry with one measured rule for each (rule, limit of each kind, unit)."""
    return rule_registry.planted(rule_registry.measured_rule(*rule) for rule in rules)


QUIET = planted_registry(("step-memory", {"compile": 2000, "link": 2000, "test": 2000}, "GB"))


class Bench:
    """A temporary build directory with a source, an object path, the planted tools and a quiet registry."""

    def __init__(self, root: Path) -> None:
        """Make the tree."""
        self.root = root
        (root / "build-kind.txt").write_text(f"{KIND}\n", encoding="utf-8")
        self.tool = [sys.executable, str(root / "tool.py")]
        # The launcher takes a command for a ccache call when its program is named ccache.
        planted_ccache = root / "planted" / "ccache"
        planted_ccache.parent.mkdir()
        planted_ccache.write_text(f"#!{sys.executable}\n{PLANTED_CCACHE}", encoding="utf-8")
        planted_ccache.chmod(0o755)
        self.ccache = [str(planted_ccache)]
        (root / "tool.py").write_text(PLANTED_TOOL.replace("@STOPPED@", str(STOPPED_LIMIT_S)), encoding="utf-8")
        self.limit_wrapper = root / "limit_wrapper.py"
        self.limit_wrapper.write_text(LIMIT_WRAPPER.replace("@STOPPED@", str(STOPPED_LIMIT_S)), encoding="utf-8")
        self.source = root / "source.cpp"
        self.source.write_text("int main() { return 0; }\n", encoding="utf-8")
        self.object = root / "out" / "source.o"
        self.object.parent.mkdir()
        self.record_path = cost_record.record_file(self.object)
        # The directory of the planted ledgers.  A ledger with no row has no file.
        self.ledgers = root / "ledgers"
        self.ledgers.mkdir()
        self.registry = root / "registry.txt"
        self.registry.write_text(QUIET, encoding="utf-8")
        # The cost store of the bench is in a root of the caches of its own.
        self.caches = root / "caches"
        self.env = proc.environment(
            {
                "CRUCIBLE_BUILD_REGISTRY": str(self.registry),
                "CRUCIBLE_BUILD_LEDGERS": str(self.ledgers),
                cache_root.ROOT_VARIABLE: str(self.caches),
            }
        )
        # A case that needs a CI runner sets GITHUB_ACTIONS itself, so each
        # verdict is the same on a CI runner and on the build host.
        for name in (
            "CCACHE_STATSLOG",
            "CCACHE_DISABLE",
            "CCACHE_RECACHE",
            "CCACHE_READONLY",
            "GITHUB_ACTIONS",
            cost_meter.INSTRUCTIONS_ENV,
            cost_meter.CCACHE_PREFIX_ENV,
            cost_meter.COMPILER_COUNT_ENV,
        ):
            self.env.pop(name, None)

    def argv(self, tool: list[str], link: bool = False, output: Path | None = None) -> list[str]:
        """Return the command line of the launcher in front of one tool."""
        target = str(output or self.object)
        if link:
            return [sys.executable, "-S", *LAUNCHER, "--link", *tool, str(self.object), "-o", target]
        return [sys.executable, "-S", *LAUNCHER, *tool, "-o", target, "-c", str(self.source)]

    def launch(
        self,
        tool: list[str],
        link: bool = False,
        output: Path | None = None,
        variables: dict[str, str] | None = None,
        **env: str,
    ) -> proc.Completed:
        """Run the launcher in front of one tool and wait for it, with `variables` and `env` in its environment."""
        environment = {**self.env, **(variables or {}), **env}
        return proc.run(proc.Command(self.argv(tool, link, output), timeout_s=LAUNCH_TIMEOUT_S, env=environment))

    def launch_limited(
        self, tool: list[str], hard_limit_s: int, link: bool = False, output: Path | None = None, **env: str
    ) -> proc.Completed:
        """Run the launcher in front of one tool with a hard CPU limit on the launcher, and wait for it."""
        argv = [sys.executable, "-S", "-c", HARD_LIMIT, str(hard_limit_s), *self.argv(tool, link, output)]
        return proc.run(proc.Command(argv, timeout_s=LAUNCH_TIMEOUT_S, env={**self.env, **env}))

    def record(self, output: Path | None = None) -> dict[str, object]:
        """Return the record of an output, or an empty dictionary."""
        try:
            return json.loads(cost_record.record_file(output or self.object).read_text(encoding="utf-8"))
        except OSError, ValueError:
            return {}

    def table(self, text: str) -> None:
        """Write the registry of the test."""
        self.registry.write_text(text, encoding="utf-8")

    def ledger(self, rule: str, rows: str) -> None:
        """Write the planted ledger of one rule with these rows after its head lines."""
        Path(cost_meter.ledger_file(rule, str(self.ledgers))).write_text(
            f"# a planted ledger\nformat 1\nrule {rule}\n{rows}", encoding="utf-8"
        )


class Verdicts:
    """The verdict lines and the failed cases of one group of cases."""

    def __init__(self) -> None:
        """Start with no verdict."""
        self.lines: list[str] = []
        self.failures: list[str] = []

    def expect(self, name: str, holds: bool) -> None:
        """Record the verdict of one case."""
        self.lines.append(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            self.failures.append(name)


def cost_of(record: dict[str, object]) -> dict[str, object]:
    """Return the part cost of a record, or an empty part when the record holds none."""
    cost = record.get("cost")
    return cost if isinstance(cost, dict) else {}


def count_files(output: Path) -> list[Path]:
    """Return each file of the counts of an output: the file of a step, with or without its process id."""
    return sorted(output.parent.glob(f"{output.name}{cost_meter.COMPILER_COUNT_SUFFIX}*"))


def last_finding(stderr: bytes) -> check_report.Finding | None:
    """Return the finding of the last line of standard error, or None."""
    lines = stderr.decode().splitlines()
    return check_report.parse_line(lines[-1]) if lines else None


def run_killed_counts(bench: Bench, verdicts: Verdicts, full_count: object) -> None:
    """The count of a miss whose ccache runs the compiler again after a killed run, or that a stale meter writes into.

    Args:
        bench: The bench
        verdicts: The verdicts
        full_count: The count of the compiler run of one full miss, or None on a host with no counter
    """
    expect = verdicts.expect
    if not isinstance(full_count, int):
        verdicts.lines.append("  skip the counts of a killed compiler run: this host gives no counter")
        return
    result = bench.launch([*bench.ccache, *bench.tool], PLANTED_HIT="0", PLANTED_TWICE="1")
    count = cost_of(bench.record()).get(cost_record.COMPILER_COUNT_KEY)
    expect(
        f"a miss whose compiler run a signal ended, and that ccache runs again, counts only the full run "
        f"({count} against {full_count} for one full run)",
        result.exit == 0
        and bench.record().get("result") == "built"
        and isinstance(count, int)
        and count < full_count * 2
        and not count_files(bench.object),
    )
    stale = [
        Path(f"{bench.object}{cost_meter.COMPILER_COUNT_SUFFIX}"),
        Path(f"{bench.object}{cost_meter.COMPILER_COUNT_SUFFIX}.1"),
    ]
    result = bench.launch(
        [*bench.ccache, *bench.tool], PLANTED_HIT="0", PLANTED_STALE=os.pathsep.join(str(path) for path in stale)
    )
    count = cost_of(bench.record()).get(cost_record.COMPILER_COUNT_KEY)
    expect(
        f"a meter of an earlier step that a stop of the build left running writes into the file of that step, and "
        f"the count of this step stays the count of its own run ({count} against {full_count})",
        result.exit == 0 and isinstance(count, int) and count < full_count * 2,
    )
    result = bench.launch([*bench.ccache, *bench.tool], PLANTED_HIT="0")
    expect(
        "the next compile of the output removes each file of the counts of an earlier step",
        result.exit == 0 and not count_files(bench.object),
    )


def run_records(bench: Bench, verdicts: Verdicts) -> None:
    """The status, the output and the record of a compile, a failed compile, a signal and a ccache hit."""
    expect = verdicts.expect
    result = bench.launch(bench.tool)
    expect(
        "a compile passes its status and its output unchanged",
        result.exit == 0 and result.stdout == b"tool stdout\n" and result.stderr == b"tool stderr\n",
    )
    first = bench.record()
    expect(
        "a compile gives a built record with its time, its source and the output size",
        first.get("step") == "compile"
        and first.get("result") == "built"
        and first.get("output_bytes") == bench.object.stat().st_size
        and float(first["cost"]["cpu_s"]) > 0
        and first.get("source") == str(bench.source),
    )
    expect("the stats log of the call is removed", not Path(f"{bench.object}.ccache-stats").exists())
    host_counts = cost_meter.host_gives_counter()
    counted = first["cost"].get(cost_record.COMPILER_COUNT_KEY)
    expect(
        f"a compile record holds the user instructions of the compiler run exactly when the host gives a counter, "
        f"and a compile with no ccache holds no ccache part "
        f"(this host: {'a counter' if host_counts else 'no counter'})",
        ((isinstance(counted, int) and counted > 0) if host_counts else counted is None)
        and cost_record.CCACHE_COUNT_KEY not in cost_of(first)
        and "instructions" not in cost_of(first),
    )
    bench.launch(bench.tool, variables={cost_meter.INSTRUCTIONS_ENV: "0"})
    expect(
        f"with {cost_meter.INSTRUCTIONS_ENV}=0, a compile record holds no instruction count",
        bench.record().get("result") == "built" and cost_record.COMPILER_COUNT_KEY not in cost_of(bench.record()),
    )

    result = bench.launch(bench.tool, PLANTED_MODE="fail")
    expect(
        "a failed compile passes status 1 and gives a failed record",
        result.exit == 1 and bench.record().get("result") == "failed",
    )

    result = bench.launch(bench.tool, PLANTED_MODE="term")
    expect(
        "a compile that ends on SIGTERM makes the launcher end on SIGTERM",
        result.exit == -signal.SIGTERM and b"Traceback" not in result.stderr,
    )

    bench.record_path.unlink()
    result = proc.run(
        proc.Command(
            [sys.executable, "-S", *LAUNCHER, sys.executable, "-c", "print(7)"],
            timeout_s=LAUNCH_TIMEOUT_S,
            env=bench.env,
        )
    )
    expect(
        "a command with no output runs and writes no record",
        result.exit == 0 and result.stdout == b"7\n" and not bench.record_path.exists(),
    )

    bench.launch(bench.tool)
    result = bench.launch([*bench.ccache, *bench.tool], variables={cost_meter.INSTRUCTIONS_ENV: "0"}, PLANTED_HIT="1")
    hit = bench.record()
    expect(
        f"with {cost_meter.INSTRUCTIONS_ENV}=0, a ccache hit gives a hit record with no time, and no last cost when "
        f"no compile through ccache made its object, also after a compile of the same output with no ccache",
        result.exit == 0
        and hit.get("result") == "hit"
        and "cost" not in hit
        and "last_cost" not in hit
        and hit.get("output_bytes") == len(b"cached object"),
    )
    expect("a ccache hit runs no meter and leaves no file of counts", not count_files(bench.object))
    outer = bench.root / "outer.log"
    result = bench.launch([*bench.ccache, *bench.tool], PLANTED_HIT="0", CCACHE_STATSLOG=str(outer))
    expect(
        "a ccache miss gives a built record, and the counters reach the stats log of the build",
        result.exit == 0
        and bench.record().get("result") == "built"
        and "cache_miss" in outer.read_text(encoding="utf-8"),
    )
    missed = bench.record().get("cost", {})
    compiler_count = missed.get(cost_record.COMPILER_COUNT_KEY)
    rest_count = missed.get(cost_record.CCACHE_COUNT_KEY)
    expect(
        f"a ccache miss records the count of the compiler run alone, and the rest of the step apart, exactly when "
        f"the host gives a counter, and the launcher removes the file of counts (this host: "
        f"{'a counter' if host_counts else 'no counter'})",
        (
            (isinstance(compiler_count, int) and compiler_count > 0 and isinstance(rest_count, int) and rest_count > 0)
            if host_counts
            else compiler_count is None and rest_count is None
        )
        and result.stdout == b"tool stdout\n"
        and result.stderr == b"tool stderr\n"
        and not count_files(bench.object),
    )
    result = bench.launch([*bench.ccache, *bench.tool], PLANTED_HIT="0", CCACHE_PREFIX=shutil.which("env") or "env")
    expect(
        "with CCACHE_PREFIX in the environment, the launcher sets no meter, and the record holds no count",
        result.exit == 0
        and bench.record().get("result") == "built"
        and cost_record.COMPILER_COUNT_KEY not in cost_of(bench.record())
        and cost_record.CCACHE_COUNT_KEY not in cost_of(bench.record()),
    )
    result = bench.launch([*bench.ccache, *bench.tool], PLANTED_HIT="0", PLANTED_MODE="fail")
    expect(
        "a failed compile through ccache passes status 1 and the output of the compiler through the meter",
        result.exit == 1
        and bench.record().get("result") == "failed"
        and result.stdout == b"tool stdout\n"
        and result.stderr == b"tool stderr\n"
        and not count_files(bench.object),
    )
    run_killed_counts(bench, verdicts, compiler_count if host_counts else None)

    bench.table(planted_registry(("step-memory", {"compile": 1000, "link": 1000}, "GB")))
    result = bench.launch(bench.tool)
    expect(
        "a compile at or below the memory limit prints no line after the tool output",
        result.exit == 0 and result.stderr == b"tool stderr\n",
    )
    bench.table(
        planted_registry(("step-memory", {"compile": 0.0001}, "GB")).replace(
            " limit=compile:0.0001 ", " limit=compile:zero "
        )
    )
    result = bench.launch(bench.tool)
    expect(
        "a broken registry changes neither the status nor the output",
        result.exit == 0 and result.stderr == b"tool stderr\n",
    )


def store_entries(caches: Path) -> list[Path]:
    """Return the entries of the cost store in a root of the caches, with no temporary file."""
    directory = caches / cost_store.STORE_NAME
    return sorted(path for path in directory.glob("*/*") if not path.name.startswith("."))


def run_cost_store(bench: Bench, verdicts: Verdicts) -> None:
    """The cost store: a compile through ccache that ran the compiler writes its cost, and a hit of its object reads it."""
    expect = verdicts.expect
    through_ccache = [*bench.ccache, *bench.tool]
    bench.launch(bench.tool)
    expect("a compile with no ccache writes no entry of the cost store", not store_entries(bench.caches))
    bench.launch(through_ccache, PLANTED_HIT="0", PLANTED_MODE="fail")
    expect("a failed compile through ccache writes no entry", not store_entries(bench.caches))

    bench.launch(through_ccache, PLANTED_HIT="0")
    missed = bench.record().get("cost")
    entries = store_entries(bench.caches)
    written = entries[0].read_text(encoding="utf-8") if len(entries) == 1 else ""
    expect(
        "a miss through ccache writes one entry, which holds the cost block of its record",
        isinstance(missed, dict)
        and written.endswith("\n")
        and json.loads(written) == missed
        and cost_record.cost_from_text(written) is not None,
    )
    bench.launch(through_ccache, PLANTED_HIT="1")
    hit = bench.record()
    expect(
        "a hit of the object of the miss keeps the cost of the miss as its last cost",
        hit.get("result") == "hit" and "cost" not in hit and hit.get("last_cost") == missed,
    )
    bench.launch(through_ccache, PLANTED_HIT="1")
    expect("a second hit keeps the same last cost", bench.record().get("last_cost") == missed)
    # With no counter, a hit with no cost does not compile again (a hit with no cost of the launcher).  The cases of
    # the key then see the hit itself.
    no_counter = {cost_meter.INSTRUCTIONS_ENV: "0"}
    bench.launch([*through_ccache, "-DPLANTED_OPTION"], variables=no_counter, PLANTED_HIT="1")
    expect(
        "a hit of the same bytes under a different command keeps no last cost",
        bench.record().get("result") == "hit" and "last_cost" not in bench.record(),
    )
    bench.launch(through_ccache, variables=no_counter, PLANTED_HIT="1", PLANTED_STORED=str(bench.root / "no-copy"))
    expect(
        "a hit of different bytes under the same command keeps no last cost",
        bench.record().get("result") == "hit" and "last_cost" not in bench.record(),
    )

    shared = bench.root / "shared-copy"
    bench.launch(through_ccache, PLANTED_HIT="0", PLANTED_STORED=str(shared))
    first_cost = bench.record().get("cost")
    (bench.root / "other").mkdir()
    other = Bench(bench.root / "other")
    other.env[cache_root.ROOT_VARIABLE] = str(bench.caches)
    other.launch([*other.ccache, *other.tool], PLANTED_HIT="1", PLANTED_STORED=str(shared))
    expect(
        "a hit in a different build directory keeps the cost of the miss of the first build directory",
        other.record().get("result") == "hit" and other.record().get("last_cost") == first_cost,
    )

    before = store_entries(bench.caches)
    bench.env[cache_root.ROOT_VARIABLE] = cache_root.OFF
    bench.launch([*through_ccache, "-DCACHES_OFF"], PLANTED_HIT="0")
    expect("with the caches off, a miss writes no entry", store_entries(bench.caches) == before)
    bench.launch(through_ccache, PLANTED_HIT="1")
    expect(
        "with the caches off, a hit keeps no last cost, also when the store holds the cost of its object",
        bench.record().get("result") == "hit" and "last_cost" not in bench.record(),
    )
    bench.env[cache_root.ROOT_VARIABLE] = str(bench.caches)

    for entry in store_entries(bench.caches):
        entry.write_text("not a cost block\n", encoding="utf-8")
    bench.launch(through_ccache, variables=no_counter, PLANTED_HIT="1")
    expect(
        "a hit whose entry holds a text that cost_text() did not write keeps no last cost",
        bench.record().get("result") == "hit" and "last_cost" not in bench.record(),
    )
    if cost_meter.host_gives_counter():
        bench.launch(through_ccache, PLANTED_HIT="1")
        repaired = bench.record()
        next_hit = bench.launch(through_ccache, PLANTED_HIT="1")
        expect(
            "with a counter, a hit whose entry does not read compiles again, and the next hit keeps the cost of that "
            "compile",
            repaired.get("result") == "built"
            and next_hit.exit == 0
            and bench.record().get("result") == "hit"
            and bench.record().get("last_cost") == repaired.get("cost"),
        )


def run_store_order(bench: Bench, verdicts: Verdicts) -> None:
    """The entry of a miss before the store of ccache, a hit with no cost, and a rejected compile through ccache.

    These cases hold the order of assay.core.cost_store and a hit with no cost of the launcher.
    """
    expect = verdicts.expect
    through_ccache = [*bench.ccache, *bench.tool]
    host_counts = cost_meter.host_gives_counter()
    shown_host = "a counter" if host_counts else "no counter"

    died = bench.launch(through_ccache, PLANTED_HIT="0", PLANTED_DIES="1")
    entries = store_entries(bench.caches)
    block = json.loads(entries[0].read_text(encoding="utf-8")) if len(entries) == 1 else {}
    counted = isinstance(block.get(cost_record.COMPILER_COUNT_KEY), int)
    expect(
        f"an interrupt of ccache after its store ends the launcher on SIGINT with a failed record, and the compiler "
        f"meter wrote the entry of the object before that store, with the count of the compiler run alone when the "
        f"host gives a counter (this host: {shown_host})",
        died.exit == -signal.SIGINT
        and bench.record().get("result") == "failed"
        and len(entries) == 1
        and counted == host_counts
        and cost_record.CCACHE_COUNT_KEY not in block,
    )
    bench.launch(through_ccache, PLANTED_HIT="1")
    expect(
        "a hit of the object of that interrupted miss keeps the cost of the compiler run as its last cost, and it "
        "does not compile again",
        bench.record().get("result") == "hit" and bench.record().get("last_cost") == block,
    )

    for entry in store_entries(bench.caches):
        entry.unlink()
    log = bench.root / "recache.log"
    again = bench.launch(through_ccache, PLANTED_HIT="1", CCACHE_STATSLOG=str(log))
    record = bench.record()
    entries = store_entries(bench.caches)
    if host_counts:
        expect(
            "a hit whose entry the store dropped compiles again with CCACHE_RECACHE, and its record and the new entry "
            "of the store hold the cost of that compile, with the count of the compiler run",
            again.exit == 0
            and record.get("result") == "built"
            and isinstance(cost_of(record).get(cost_record.COMPILER_COUNT_KEY), int)
            and len(entries) == 1
            and json.loads(entries[0].read_text(encoding="utf-8")) == record.get("cost")
            and "recache" in log.read_text(encoding="utf-8")
            and not Path(f"{bench.object}{cost_meter.COMPILER_COUNT_SUFFIX}").exists(),
        )
    else:
        expect(
            "on a host with no counter, a hit whose entry the store dropped keeps no last cost, and it does not "
            "compile again",
            again.exit == 0 and record.get("result") == "hit" and "last_cost" not in record and not entries,
        )
    if host_counts:
        run_counted_entries(bench, verdicts)

    run_rejected_hits(bench, verdicts)


def run_counted_entries(bench: Bench, verdicts: Verdicts) -> None:
    """A hit whose entry holds no count, and a miss with no count over an entry with a count, on a host with a counter.

    These cases hold a hit with no count of the launcher and the count of an entry of assay.core.cost_store.  The
    caller gives a store with one entry of the object, and that entry holds a count.
    """
    expect = verdicts.expect
    through_ccache = [*bench.ccache, *bench.tool]
    entries = store_entries(bench.caches)
    counted = entries[0].read_text(encoding="utf-8") if len(entries) == 1 else ""
    uncounted = cost_record.cost_text(cost_record.Cost(1.0, 0.8, 0.2, 1.0, 1000, 1.0, 1.0, ()))
    entries[0].write_text(f"{uncounted}\n", encoding="utf-8")
    log = bench.root / "recache-count.log"
    again = bench.launch(through_ccache, PLANTED_HIT="1", CCACHE_STATSLOG=str(log))
    record = bench.record()
    entries = store_entries(bench.caches)
    expect(
        "a hit whose entry holds no count compiles again with CCACHE_RECACHE, and its record and the entry of the "
        "store then hold the count of that compile",
        again.exit == 0
        and record.get("result") == "built"
        and isinstance(cost_of(record).get(cost_record.COMPILER_COUNT_KEY), int)
        and len(entries) == 1
        and cost_store.holds_count(entries[0].read_text(encoding="utf-8"))
        and "recache" in log.read_text(encoding="utf-8"),
    )
    counted = entries[0].read_text(encoding="utf-8") if len(entries) == 1 else counted
    bench.launch(through_ccache, variables={cost_meter.INSTRUCTIONS_ENV: "0"}, PLANTED_HIT="0")
    entries = store_entries(bench.caches)
    expect(
        "a miss with no count leaves an entry that holds a count, so a later hit keeps that count",
        "compiler_instructions" not in json.dumps(cost_of(bench.record()))
        and len(entries) == 1
        and entries[0].read_text(encoding="utf-8") == counted,
    )


def run_rejected_hits(bench: Bench, verdicts: Verdicts) -> None:
    """A hit of the object of a rejected compile gets the verdict of that compile, also on a host with no counter.

    These cases hold A CCACHE HIT of the launcher.  With CRUCIBLE_COUNT_INSTRUCTIONS=0, the launcher sees a host with
    no counter, and a hit with no cost does not compile again.
    """
    expect = verdicts.expect
    through_ccache = [*bench.ccache, *bench.tool]
    no_counter = {cost_meter.INSTRUCTIONS_ENV: "0"}
    for entry in store_entries(bench.caches):
        entry.unlink()
    bench.table(planted_registry(("step-memory", {"compile": 0.0001}, "GB")))
    heavy = [*through_ccache, "-DPLANTED_HEAVY"]
    copy = bench.root / "heavy-copy"
    rejected = bench.launch(heavy, PLANTED_HIT="0", PLANTED_STORED=str(copy))
    rejected_cost = bench.record().get("cost")
    entries = store_entries(bench.caches)
    expect(
        "a compile through ccache above the memory limit is rejected, and the store keeps its cost under the key of "
        "its object, while ccache keeps the object",
        rejected.exit == 1
        and bench.record().get("result") == "rejected"
        and copy.exists()
        and len(entries) == 1
        and json.loads(entries[0].read_text(encoding="utf-8")) == rejected_cost,
    )
    log = bench.root / "rejected-hit.log"
    hit = bench.launch(heavy, variables=no_counter, PLANTED_HIT="1", PLANTED_STORED=str(copy), CCACHE_STATSLOG=str(log))
    record = bench.record()
    found_line = last_finding(hit.stderr)
    expect(
        "on a host with no counter, a hit of the object of the rejected compile is rejected with the cost of that "
        "compile: the launcher removes the object, prints a step-memory error, does not compile again, and the "
        "record holds that cost as its last cost and no cost of its own",
        hit.exit == 1
        and not bench.object.exists()
        and record.get("result") == "rejected"
        and record.get("last_cost") == rejected_cost
        and "cost" not in record
        and found_line is not None
        and found_line.check == "step-memory"
        and "made this ccache hit" in found_line.message
        and "recache" not in log.read_text(encoding="utf-8"),
    )
    bench.ledger("step-memory", "@build/out/source.o | compile | 0.5 | - | the test admits it\n")
    admitted = bench.launch(heavy, variables=no_counter, PLANTED_HIT="1", PLANTED_STORED=str(copy))
    expect(
        "a ledger row that admits the object also admits a hit of it, with no line",
        admitted.exit == 0
        and bench.object.exists()
        and bench.record().get("result") == "hit"
        and bench.record().get("last_cost") == rejected_cost
        and last_finding(admitted.stderr) is None,
    )
    Path(cost_meter.ledger_file("step-memory", str(bench.ledgers))).unlink()
    for entry in store_entries(bench.caches):
        entry.unlink()
    raced = [*through_ccache, "-DPLANTED_RACE"]
    race_copy = bench.root / "race-copy"
    died = bench.launch(raced, PLANTED_HIT="0", PLANTED_STORED=str(race_copy), PLANTED_DIES="1")
    hit = bench.launch(raced, variables=no_counter, PLANTED_HIT="1", PLANTED_STORED=str(race_copy))
    expect(
        "the compiler meter writes the entry of a compiler run above the memory limit too, so a hit after an "
        "interrupt of ccache after its store, before the launcher judges the miss, is rejected on a host with no "
        "counter",
        died.exit == -signal.SIGINT
        and len(store_entries(bench.caches)) == 1
        and hit.exit == 1
        and bench.record().get("result") == "rejected"
        and not bench.object.exists(),
    )
    bench.table(QUIET)


def run_configured_memory_ledger(bench: Bench, verdicts: Verdicts) -> None:
    """A compile above the memory limit in a build of one configuration, and the rows of one configuration.

    The registry of run_memory_ledger() holds.  The case removes the configuration of the build at its end.
    """
    expect = verdicts.expect
    configuration_file = bench.root / cost_meter.CONFIGURATION_FILE
    configuration_file.write_text("x86_64-debug-planted\n", encoding="utf-8")
    bench.ledger("step-memory", "@x86_64-debug-planted/out/source.o | compile | 0.05 | - | the row of the build\n")
    result = bench.launch(bench.tool)
    expect(
        "a row of the configuration of the build admits the compile, and the launcher prints no line",
        result.exit == 0 and bench.record().get("result") == "built" and last_finding(result.stderr) is None,
    )
    bench.ledger("step-memory", "@x86_64-debug-other/out/source.o | compile | 0.05 | - | a different build\n")
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "a row of a different configuration does not admit the compile, and the error names the configuration of "
        "the build",
        result.exit == 1
        and found_line is not None
        and "no row of the kind compile" in found_line.message
        and "for the configuration x86_64-debug-planted" in found_line.message,
    )
    bench.ledger(
        "step-memory",
        "@build/out/source.o | compile | 0.000001 | - | a row of each build under the peak\n"
        "@x86_64-debug-planted/out/source.o | compile | 0.05 | - | the row of the build\n",
    )
    result = bench.launch(bench.tool)
    expect(
        "the row of the configuration of the build takes the place of the row of each build, and admits the compile",
        result.exit == 0 and last_finding(result.stderr) is None,
    )
    configuration_file.unlink()
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "a build with no configuration reads only the row of each build, which keeps less than the peak",
        result.exit == 1 and found_line is not None and "keeps it only up to" in found_line.message,
    )


def run_memory_ledger(bench: Bench, verdicts: Verdicts) -> None:
    """A compile above the memory limit, and the rows of the ledger that admit it or do not."""
    expect = verdicts.expect
    bench.table(planted_registry(("step-memory", {"compile": 0.0002}, "GB")))
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "a compile above the memory limit of the kind compile fails, removes the object and gives a rejected record",
        result.exit == 1
        and not bench.object.exists()
        and bench.record().get("result") == "rejected"
        and found_line is not None
        and found_line.level == "error"
        and found_line.check == "step-memory"
        and "no row of the kind compile" in found_line.message,
    )
    bench.ledger("step-memory", "@build/out/source.o | compile | 0.05 | - | the test admits it\n")
    result = bench.launch(bench.tool)
    expect(
        "a ledger row of the kind compile with a reason admits the compile, and the launcher prints no line",
        result.exit == 0
        and bench.object.exists()
        and bench.record().get("result") == "built"
        and last_finding(result.stderr) is None,
    )
    bench.ledger("step-memory", "@build/out/source.o | link | 0.05 | - | a row of the kind link\n")
    result = bench.launch(bench.tool)
    expect(
        "a ledger row of the kind link does not admit the compile",
        result.exit == 1 and last_finding(result.stderr) is not None,
    )
    bench.ledger("step-memory", "@build/out/source.o | compile | 0.000001 | - | a kept value under the peak\n")
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "a row with a kept value under the peak memory with its noise does not admit the compile",
        result.exit == 1 and found_line is not None and "keeps it only up to" in found_line.message,
    )
    bench.ledger("step-memory", f"@build/out/source.o | {KIND} | 0.05 | - | a row with a build kind\n")
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "a row with a KIND that is no kind of the rule does not admit the compile, and the error gives the line of "
        "the row",
        result.exit == 1 and found_line is not None and "step-memory.txt:4: " in found_line.message,
    )
    bench.ledger("step-memory", "out/source.o | compile | 0.05 | - | not an output of the build directory\n")
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "a row whose PATH does not name an output of the build directory does not admit the compile, and the "
        "error gives the line of the row",
        result.exit == 1 and found_line is not None and "step-memory.txt:4: " in found_line.message,
    )
    bench.ledger("step-memory", "@build/out/source.o | compile | 0.05 | - | -\n")
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "a row with no reason does not admit the compile, and the error gives the line of the row",
        result.exit == 1 and found_line is not None and "step-memory.txt:4: " in found_line.message,
    )
    run_configured_memory_ledger(bench, verdicts)
    (bench.root / "build-kind.txt").unlink()
    result = bench.launch(bench.tool)
    found_line = last_finding(result.stderr)
    expect(
        "with no build directory above the output, no row admits the compile",
        result.exit == 1 and found_line is not None and "build-kind.txt" in found_line.message,
    )


def is_stopped_at_limit(result: proc.Completed, record: dict[str, object], program: str) -> bool:
    """Tell if a step whose child a CPU limit of its own stopped ended with status 1, and the launcher named the death.

    The kernel sends SIGKILL when a process reaches RLIMIT_CPU.  The planted tool and the GCC driver each write the
    message of GCC for a child that a signal ended, with KILLED_TEXT, and end with status 1.  The launcher forwards
    that text, and it reads the signal from it.  The child has a limit of STOPPED_LIMIT_S, far below the limit of the
    launcher.  So the line of the check loop-step names the program and SIGKILL, and it says that the limit of the
    launcher cannot explain the time, whatever the load of the host.
    """
    cpu_s = cost_of(record).get("cpu_s")
    if KILLED_TEXT not in result.stderr or record.get("result") != "failed" or not isinstance(cpu_s, int | float):
        return False
    found = last_finding(result.stderr)
    return (
        result.exit == 1
        and found is not None
        and found.level == "error"
        and found.check == step_meter.LIMIT_CHECK
        and f"{program} of the " in found.message
        and "died by SIGKILL at " in found.message
        and "the limit cannot explain " in found.message
    )


def run_cpu_limit(bench: Bench, verdicts: Verdicts) -> None:
    """The CPU limit that the launcher gives a step, and a planted link and a planted compile that a limit stops.

    No case gives the launcher a hard limit that it can reach.  The launcher, the planted tool and the start of each
    Python process then stay out of the limit that stops the process that runs away, whatever the memory pressure of
    the host charges to them.
    """
    expect = verdicts.expect
    planted = PLANTED_HARD_LIMIT_S
    told = f"tool cpu limit {planted} {planted}".encode()
    linked = bench.root / "out" / "program"
    result = bench.launch_limited(bench.tool, planted, link=True, output=linked, PLANTED_MODE="limit")
    expect(
        f"a link gets the CPU limit of the launcher, which keeps a lower hard limit of {planted} s, as an equal soft "
        f"and hard limit",
        result.exit == 0 and told in result.stdout and bench.record(linked).get("result") == "built",
    )
    result = bench.launch_limited(bench.tool, planted, PLANTED_MODE="limit")
    expect(
        f"a compile gets the CPU limit of the launcher, which keeps a lower hard limit of {planted} s, as an equal "
        f"soft and hard limit",
        result.exit == 0 and told in result.stdout and bench.record().get("result") == "built",
    )
    utils = str(Path(step_meter.__file__).resolve().parents[2])
    for step, limit in (("compile", step_meter.COMPILE_CPU_LIMIT_S), ("link", step_meter.LINK_CPU_LIMIT_S)):
        limited = (sys.executable, "-S", "-c", HARD_LIMIT, str(planted))
        probe = (sys.executable, "-S", "-c", MEASURE_LIMIT, utils, str(limit))
        measured = proc.run(proc.Command([*limited, *probe], timeout_s=LAUNCH_TIMEOUT_S, env=bench.env))
        expect(
            f"the measurement of a {step} holds the lower hard limit of {planted} s and not the limit of {limit} s, "
            f"so the judge of the launcher reads the limit that each process of the step had",
            measured.exit == 0 and f"measured limit {planted}".encode() in measured.stdout,
        )
    result = bench.launch(bench.tool, link=True, output=linked, PLANTED_MODE="spin")
    expect(
        f"a link whose child a CPU limit of its own stops ends with status 1, keeps the message of the tool, and gets "
        f"an error line of the check {step_meter.LIMIT_CHECK} that names the child, SIGKILL, and a time that the "
        f"limit of the launcher cannot explain",
        is_stopped_at_limit(result, bench.record(linked), "spinner"),
    )
    result = bench.launch(bench.tool, PLANTED_MODE="spin")
    expect(
        f"a compile whose child a CPU limit of its own stops ends with status 1, keeps the message of the tool, and "
        f"gets an error line of the check {step_meter.LIMIT_CHECK} that names the child, SIGKILL, and a time that "
        f"the limit of the launcher cannot explain",
        is_stopped_at_limit(result, bench.record(), "spinner"),
    )


def run_compiler_heap(bench: Bench, verdicts: Verdicts) -> None:
    """The settings of glibc of a compiler run: huge pages, on the direct path and behind ccache, and none for a link."""
    bench.table(QUIET)
    bench.env.pop(cost_meter.TUNABLES_ENV, None)
    huge = f"tool heap {cost_meter.HUGE_HEAP}\n".encode()
    direct = bench.launch(bench.tool, PLANTED_MODE="heap")
    verdicts.expect("a direct compile gets a heap with huge pages", direct.exit == 0 and huge in direct.stdout)
    missed = bench.launch([*bench.ccache, *bench.tool], PLANTED_MODE="heap")
    verdicts.expect(
        "the compiler run of a ccache miss gets a heap with huge pages", missed.exit == 0 and huge in missed.stdout
    )
    linked = bench.launch(bench.tool, link=True, PLANTED_MODE="heap")
    verdicts.expect("a link gets no settings of glibc", linked.exit == 0 and b"tool heap None\n" in linked.stdout)
    own = "glibc.malloc.hugetlb=0"
    chosen = bench.launch(bench.tool, variables={cost_meter.TUNABLES_ENV: own}, PLANTED_MODE="heap")
    verdicts.expect(
        "a compile keeps the settings of glibc of the caller",
        chosen.exit == 0 and f"tool heap {own}\n".encode() in chosen.stdout,
    )


def run_step_limit(verdicts: Verdicts) -> None:
    """judge() of the launcher at the hard stop of each step, with planted measurements of a step that ran long.

    main() runs the cases before the groups start their threads, because the
    cases set GITHUB_ACTIONS in this process.
    """
    expect = verdicts.expect

    def step_run(cpu_s: float) -> cost_meter.Measurement:
        """Return a planted measurement of a step with no CPU limit on it."""
        return cost_meter.Measurement(0, cpu_s, 0.0, cpu_s, 1024, 1.0, 1.0, None)

    for step, limit in (("compile", step_meter.COMPILE_CPU_LIMIT_S), ("link", step_meter.LINK_CPU_LIMIT_S)):
        budget = {step: 2000.0}
        expect(
            f"the CPU limit of a {step} is {limit} s, and no registry row gives it",
            step_meter.cpu_limit(step)[0] == limit,
        )
        with check_report.github_actions(False):
            result, line = step_meter.judge(step, "out", step_run(limit - 1.0), budget)
            expect(
                f"a {step} under the hard stop gives no line, however long it ran, because no rule judges its CPU time",
                result == "built" and line is None,
            )
            result, line = step_meter.judge(step, "out", step_run(limit + 1.0), budget)
            expect(
                f"off a CI runner, a {step} past the hard stop with no CPU limit on it is rejected with an error",
                result == "rejected"
                and line is not None
                and line[0] == "error"
                and line[1] == step_meter.LIMIT_CHECK
                and f"hard limit of {limit} s" in line[2]
                and "removed the output" in line[2],
            )
        with check_report.github_actions(True):
            result, line = step_meter.judge(step, "out", step_run(limit + 1.0), budget)
            expect(
                f"on a CI runner, a {step} past the hard stop runs to its end, and the line is a demoted warning",
                result == "built"
                and line is not None
                and line[0] == "warning"
                and line[1] == step_meter.LIMIT_CHECK
                and "demoted" in line[2],
            )
    run_failure_lines(expect)
    run_child_deaths(expect)
    run_host_words(expect)
    run_hit_judge(expect)


def failed_run(cpu_s: float, limit_s: int, exit_code: int = 1) -> cost_meter.Measurement:
    """Return a planted measurement of a failed step: all of its CPU time is user time, at a load of 210."""
    return cost_meter.Measurement(exit_code, cpu_s, 0.0, 2 * cpu_s, 1024, 210.0, 1.0, limit_s)


def is_limit_line(line: tuple[str, str, str] | None, *words: str) -> bool:
    """Tell if a line is an error of the check loop-step that holds each of the words and the words of the host."""
    return (
        line is not None
        and line[:2] == ("error", step_meter.LIMIT_CHECK)
        and all(word in line[2] for word in words)
        and "s of user CPU and 0.0 s of system CPU" in line[2]
        and "The load average of one minute was 210.0 at its start and " in line[2]
    )


def run_failure_lines(expect: Callable[[str, bool], None]) -> None:
    """The line of a failed step for each arm of failure_line(), with planted measurements."""
    budget = {"compile": 2000.0, "link": 2000.0}
    kill = (int(signal.SIGKILL), "cc1plus")
    with check_report.github_actions(False):
        for cpu_s in STOPPED_CPU_S:
            result, line = step_meter.judge("compile", "out", failed_run(cpu_s, 1), budget, death=kill)
            expect(
                f"a program that died by SIGKILL at {cpu_s} s of exact CPU time under a limit of 1 s gets the line "
                f"that the CPU limit stopped it, because the clock of the limit runs ahead of the exact CPU time",
                result == "failed"
                and is_limit_line(
                    line,
                    f"cc1plus of the compile job died by SIGKILL at {cpu_s:.1f} s CPU",
                    "hard limit of 1 s",
                    "so the CPU limit stopped it",
                ),
            )
        result, line = step_meter.judge("link", "out", failed_run(150.9, 150), budget, death=(9, "ld.mold"))
        expect(
            "a SIGKILL at the upper bound of the limit, the limit plus the overrun, is the limit",
            is_limit_line(
                line, "ld.mold of the link job died by SIGKILL at 150.9 s CPU", "so the CPU limit stopped it"
            ),
        )
        for cpu_s in (539.7, 2.0):
            result, line = step_meter.judge("link", "out", failed_run(cpu_s, 150), budget, death=(9, "ld.mold"))
            expect(
                f"a SIGKILL at {cpu_s} s, out of the bounds of the limit of 150 s, gets the line that the limit cannot "
                f"explain the time and that a different killer or a stay in the kernel ended the program",
                result == "failed"
                and is_limit_line(
                    line,
                    f"ld.mold of the link job died by SIGKILL at {cpu_s:.1f} s CPU",
                    f"the limit cannot explain {cpu_s:.1f} s",
                    "a stay in the kernel",
                ),
            )
        result, line = step_meter.judge("compile", "out", failed_run(0.3, 600), budget, death=(11, "cc1plus"))
        expect(
            "a program that another signal ended gets a line that names the signal, also after a short time",
            is_limit_line(line, "cc1plus of the compile job died by SIGSEGV after 0.3 s CPU"),
        )
        result, line = step_meter.judge("compile", "out", failed_run(0.9, 1), budget)
        expect(
            "a step with no signal in its status or its text and at least the lower bound of its limit gets its "
            "status and its time, and no word of the limit",
            is_limit_line(line, "failed with status 1 after 0.9 s CPU", "nor the text of its driver names a signal")
            and line is not None
            and "no single process" not in line[2],
        )
        result, line = step_meter.judge("link", "out", failed_run(400.0, 150), budget)
        expect(
            "a step with no signal and a time past the upper bound of its limit gets the line that no single "
            "process at the limit gives that time",
            is_limit_line(
                line, "failed with status 1 after 400.0 s CPU", "no single process at the limit gives 400.0 s"
            ),
        )
        expect(
            "a step with no signal under the lower bound of its limit gets no line",
            step_meter.judge("compile", "out", failed_run(0.3, 1), budget) == ("failed", None),
        )
        run = failed_run(0.9, 1, exit_code=-9)
        result, line = step_meter.judge(
            "compile", "out", run, budget, death=step_meter.death_of(run, ["/usr/bin/tool", "-o", "out"], "")
        )
        expect(
            "a command that SIGKILL ended itself gets the signal from its status, with the name of its program",
            is_limit_line(line, "tool of the compile job died by SIGKILL at 0.9 s CPU", "so the CPU limit stopped it"),
        )


def run_child_deaths(expect: Callable[[str, bool], None]) -> None:
    """The two messages of GCC that name the signal of a child of the driver, with planted text."""
    mold = ["g++", "-fuse-ld=mold", "-o", "out"]
    linked = "noise\ncollect2: fatal error: ld terminated with signal 9 [Killed]\ncompilation terminated.\n"
    expect(
        "the line of collect2 gives SIGKILL and names the linker ld.mold of a command with -fuse-ld=mold",
        step_meter.child_death(linked, mold) == (9, "ld.mold"),
    )
    expect(
        "the line of collect2 names the linker ld of a command with no -fuse-ld",
        step_meter.child_death(linked, ["g++", "-o", "out"]) == (9, "ld"),
    )
    compiled = "g++-16p: fatal error: Killed signal terminated program cc1plus\ncompilation terminated.\n"
    expect(
        "the line of the driver gives SIGKILL from the name of the signal, and names the program",
        step_meter.child_death(compiled, mold) == (9, "cc1plus"),
    )
    crashed = "g++: internal compiler error: Segmentation fault signal terminated program cc1plus\n"
    expect(
        "the line of the driver for a signal other than SIGKILL gives that signal",
        step_meter.child_death(crashed, mold) == (11, "cc1plus"),
    )
    wrapped = "g++: fatal error: Killed signal terminated program /usr/bin/python3\n"
    expect(
        "the line of the driver names a program of a path by its base name, as the program of a -wrapper",
        step_meter.child_death(wrapped, mold) == (9, "python3"),
    )
    near = (
        "collect2: error: ld returned 1 exit status\n"
        "note: collect2: fatal error: ld terminated with signal 9 [Killed] in a quote\n"
        "g++: fatal error: Killed signal terminated program cc1plus and more\n"
        "g++: fatal error: Unknown name signal terminated program cc1plus\n"
    )
    expect(
        "a text with no exact message of GCC gives no signal",
        step_meter.child_death(near, mold) is None,
    )
    expect(
        "a step that ended with status 0 has no death, whatever its text says",
        step_meter.death_of(failed_run(1.0, 1, exit_code=0), mold, linked) is None,
    )


def run_host_words(expect: Callable[[str, bool], None]) -> None:
    """The words of the line of a step at its CPU limit about its CPU time, the load and the memory pressure."""
    some = "some avg10=12.50 avg60=3.00 avg300=1.00 total=123456"
    pressure = f"{some}\nfull avg10=4.25 avg60=1.00 avg300=0.50 total=6543\n"
    expect(
        "the memory pressure gives the some and the full average of 10 s",
        step_meter.parse_memory_pressure(pressure) == (12.5, 4.25),
    )
    expect(
        "a memory pressure with no full line, or with a value that is not a number, gives no pressure",
        step_meter.parse_memory_pressure(pressure.splitlines()[0]) is None
        and step_meter.parse_memory_pressure(pressure.replace("12.50", "x")) is None
        and step_meter.parse_memory_pressure("") is None,
    )
    stopped = cost_meter.Measurement(-9, 12.0, 1019.0, 1100.0, 1024, 230.0, 1.0, 600)
    words = step_meter.host_words(stopped, 250.5, (12.5, 4.25))
    expect(
        f"the words give the user and the system CPU time, the load at the start and at the end, and the pressure: "
        f"{words}",
        "It used 12.0 s of user CPU and 1019.0 s of system CPU" in words
        and "was 230.0 at its start and 250.5 at its end" in words
        and "12.50 % some and 4.25 % full" in words
        and not words.endswith("."),
    )
    unread = step_meter.host_words(cost_meter.Measurement(-9, 1.0, 0.0, 1.0, 1024, -1.0, 1.0, 1), None, None)
    expect(
        f"a load that the meter did not read is unknown, and a host with no pressure file says so: {unread}",
        "was unknown at its start and unknown at its end" in unread
        and f"no memory pressure ({step_meter.MEMORY_PRESSURE_FILE})" in unread,
    )


def run_hit_judge(expect: Callable[[str, bool], None]) -> None:
    """judge_hit() of the launcher with planted costs of the compile that made the object of a hit (A CCACHE HIT)."""

    def made(cpu_s: float, peak_gb: float) -> cost_record.Cost:
        """Return a planted cost of a compile with this CPU time and this peak memory."""
        return cost_record.Cost(cpu_s, cpu_s, 0.0, cpu_s, int(peak_gb * cost_meter.KB_PER_GB), 1.0, 1.0)

    budget = {"compile": 1.0}
    output = "/no-build-directory/out.o"
    with check_report.github_actions(False):
        expect(
            "a hit with no cost of its compile is a hit with no line",
            step_meter.judge_hit("compile", output, None, budget) == (cost_record.HIT, None),
        )
        expect(
            "a hit whose compile took less memory and CPU time than the limits is a hit with no line",
            step_meter.judge_hit("compile", output, made(1.0, 0.5), budget) == (cost_record.HIT, None),
        )
        result, line = step_meter.judge_hit("compile", output, made(1.0, 2.0), budget)
        expect(
            "a hit whose compile took more memory than the limit is rejected with a step-memory error that names the "
            "compile of the hit",
            result == "rejected"
            and line is not None
            and line[:2] == ("error", step_meter.MEMORY_RULE)
            and line[2].startswith("the compile that made this ccache hit took 2.00 GB"),
        )
        expect(
            "off a CI runner, a hit whose cost holds more CPU time than the hard stop is a hit with no line, because "
            "the cost holds the CPU time of each process of the step together, and the stop applies to each process",
            step_meter.judge_hit("compile", output, made(step_meter.COMPILE_CPU_LIMIT_S + 1.0, 0.5), budget)
            == (cost_record.HIT, None),
        )


def run_ci_memory(bench: Bench, verdicts: Verdicts) -> None:
    """On a CI runner, a compile above the memory limit still fails."""
    bench.table(planted_registry(("step-memory", {"compile": 0.0002}, "GB")))
    result = bench.launch(bench.tool, GITHUB_ACTIONS="true")
    found_line = last_finding(result.stderr)
    verdicts.expect(
        "on a CI runner, a compile above the memory limit still fails and removes the object",
        result.exit == 1
        and not bench.object.exists()
        and bench.record().get("result") == "rejected"
        and found_line is not None
        and found_line.level == "error"
        and found_line.check == "step-memory",
    )


def run_link(bench: Bench, verdicts: Verdicts) -> None:
    """The record of a link, and a link above the memory limit."""
    expect = verdicts.expect
    linked = bench.root / "out" / "program"
    bench.launch(bench.tool)
    result = bench.launch(bench.tool, link=True, output=linked)
    link_record = bench.record(linked)
    expect(
        "a link gives a built record of step link, with no source and no instruction count",
        result.exit == 0
        and link_record.get("step") == "link"
        and link_record.get("result") == "built"
        and "source" not in link_record
        and link_record.get("output") == str(linked)
        and not any(key.endswith("instructions") for key in link_record["cost"]),
    )
    bench.table(planted_registry(("step-memory", {"compile": 2000, "link": 0.0002}, "GB")))
    result = bench.launch(bench.tool, link=True, output=linked)
    found_line = last_finding(result.stderr)
    expect(
        "a link above the memory limit of the kind link fails with a step-memory error",
        result.exit == 1
        and not linked.exists()
        and found_line is not None
        and found_line.check == "step-memory"
        and "the kind link" in found_line.message,
    )
    benched = bench.root / "bench" / "bench_program"
    benched.parent.mkdir()
    result = bench.launch(bench.tool, link=True, output=benched)
    expect(
        "a link into the directory bench of the build above the memory limit is built with no line, because no "
        "measured rule judges it",
        result.exit == 0
        and benched.exists()
        and last_finding(result.stderr) is None
        and bench.record(benched).get("result") == "built",
    )


def run_interrupt(bench: Bench, verdicts: Verdicts) -> None:
    """An interrupt of the process group makes the launcher end on SIGINT."""
    # assay.core.proc starts the launcher in a process group of its own, and the ID of that group is the pid of the
    # launcher.
    running = proc.start(
        proc.Command(bench.argv(bench.tool), timeout_s=LAUNCH_TIMEOUT_S, env={**bench.env, "PLANTED_MODE": "sleep"})
    )
    marker = Path(f"{bench.object}.started")
    deadline = time.monotonic() + 20
    while not marker.exists() and time.monotonic() < deadline:
        time.sleep(0.02)
    os.killpg(running.pid, signal.SIGINT)
    interrupted = running.wait()
    verdicts.expect(
        "an interrupt of the process group makes the launcher end on SIGINT, with no traceback",
        interrupted.exit == -signal.SIGINT and b"Traceback" not in interrupted.stderr,
    )


def run_real_tools(bench: Bench, verdicts: Verdicts, cxx: str | None) -> None:
    """The real compiler at a compile, a link and the CPU limit, and the real ccache when it is on PATH."""
    expect = verdicts.expect
    real_ccache = shutil.which("ccache")
    if cxx:
        program = bench.root / "out" / "real-program"
        bench.object.unlink(missing_ok=True)
        compiled_run = bench.launch([cxx])
        linked_run = bench.launch([cxx], link=True, output=program)
        expect(
            "the real compiler: a compile and a link give built records",
            compiled_run.exit == 0
            and linked_run.exit == 0
            and bench.record().get("result") == "built"
            and bench.record(program).get("result") == "built"
            and proc.run(
                proc.Command(
                    [str(program)], timeout_s=PROGRAM_TIMEOUT_S, stdout=proc.Output.INHERIT, stderr=proc.Output.INHERIT
                )
            ).exit
            == 0,
        )

        bench.source.write_text(SPIN_SOURCE, encoding="utf-8")
        stopped_run = bench.launch([cxx, *SPIN_FLAGS, "-wrapper", f"{sys.executable},{bench.limit_wrapper}"])
        expect(
            "the real compiler: a compile whose compiler proper a CPU limit of its own stops ends with status 1, the "
            "launcher reads SIGKILL from the message of the driver, which names the program of the wrapper that it "
            "started, the line says that the limit of the launcher cannot explain the time, and the driver reports "
            "no internal compiler error",
            is_stopped_at_limit(stopped_run, bench.record(), os.path.basename(sys.executable))
            and b"internal compiler error" not in stopped_run.stderr,
        )
        bench.source.write_text("int main() { return 0; }\n", encoding="utf-8")
    if cxx and real_ccache:
        config = bench.root / "ccache.conf"
        config.write_text("", encoding="utf-8")
        env = {"CCACHE_DIR": str(bench.root / "ccache"), "CCACHE_CONFIGPATH": str(config), "CCACHE_NOHASHDIR": "1"}
        bench.source.write_text(HEADER_SOURCE, encoding="utf-8")
        bench.object.unlink(missing_ok=True)
        direct_run = bench.launch([cxx])
        direct = bench.record()
        bench.object.unlink(missing_ok=True)
        disabled_run = bench.launch([real_ccache, cxx], variables=env, CCACHE_DISABLE="1")
        disabled = bench.record()
        bench.object.unlink(missing_ok=True)
        cold_run = bench.launch([real_ccache, cxx], variables=env)
        cold = bench.record()
        bench.object.unlink(missing_ok=True)
        warm_run = bench.launch([real_ccache, cxx], variables=env)
        warm = bench.record()
        bench.source.write_text("int main() { return 0; }\n", encoding="utf-8")
        expect(
            "the real ccache: a cold cache gives a built record, and a warm cache a hit",
            cold_run.exit == 0
            and warm_run.exit == 0
            and cold.get("result") == "built"
            and warm.get("result") == "hit"
            and warm.get("last_cost") == cold.get("cost"),
        )
        if cost_meter.host_gives_counter():
            counts = [record.get("cost", {}).get(cost_record.COMPILER_COUNT_KEY) for record in (direct, disabled, cold)]
            rest = cold.get("cost", {}).get(cost_record.CCACHE_COUNT_KEY)
            agree = all(isinstance(count, int) and count > 0 for count in counts) and all(
                abs(count - counts[0]) <= COUNT_TOLERANCE * counts[0] for count in counts[1:]
            )
            expect(
                f"the real ccache: a direct compile, a compile with CCACHE_DISABLE and a compile through a cold "
                f"cache give counts of the compiler run within {COUNT_TOLERANCE:.1%}, and the miss records the "
                f"preprocessor run and ccache apart (counts {counts}, rest {rest})",
                direct_run.exit == 0 and disabled_run.exit == 0 and agree and isinstance(rest, int) and rest > 0,
            )
        else:
            verdicts.lines.append("  skip the comparison of the counts: the host gives no exact counter")
    else:
        verdicts.lines.append(
            f"  skip the real ccache case: compiler {cxx or 'not given'}, ccache {real_ccache or 'not on PATH'}"
        )


def main(argv: list[str]) -> int:
    """Run each group of cases at the same time, each group in a bench of its own.

    Args:
        argv: The arguments: an optional --cxx COMPILER

    Returns:
        0 when each case passes, else 1
    """
    parser = argparse.ArgumentParser(prog="guard selftest tests.loop.test_step", description=__doc__.split("\n")[0])
    parser.add_argument("--cxx", help="the real C++ compiler, for the cases with the real tools")
    arguments = parser.parse_args(argv)
    groups: list[Callable[[Bench, Verdicts], None]] = [
        run_records,
        run_cost_store,
        run_store_order,
        run_memory_ledger,
        run_cpu_limit,
        run_compiler_heap,
        run_ci_memory,
        run_link,
        run_interrupt,
        lambda bench, verdicts: run_real_tools(bench, verdicts, arguments.cxx),
    ]
    verdicts = [Verdicts() for _ in groups]
    judged = Verdicts()
    run_step_limit(judged)
    with tempfile.TemporaryDirectory(prefix="loop-step-") as scratch:
        benches: list[Bench] = []
        for index in range(len(groups)):
            (Path(scratch) / str(index)).mkdir()
            benches.append(Bench(Path(scratch) / str(index)))
        with ThreadPoolExecutor(max_workers=min(proc.DEFAULT_JOBS, len(groups))) as pool:
            futures = [
                pool.submit(group, bench, verdict)
                for group, bench, verdict in zip(groups, benches, verdicts, strict=True)
            ]
            for future in futures:
                future.result()
    verdicts.insert(0, judged)
    for verdict in verdicts:
        print("\n".join(verdict.lines))
    failures = [failure for verdict in verdicts for failure in verdict.failures]
    if failures:
        print(f"tests.loop.test_step: FAILED, {len(failures)} case(s) did not hold")
        return 1
    print("tests.loop.test_step: every case passes.")
    return 0
