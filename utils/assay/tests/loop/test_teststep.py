"""The test of the test launcher `loop test-step` (assay.loop.teststep).

`guard selftest tests.loop.test_teststep` runs the test.  The cases run the
launcher as ctest starts it, on planted tests in a scratch build directory,
with a planted registry and planted ledgers.  Each case writes one line.  Exit
0 when each case holds, else 1.
"""

import json
import os
import resource
import signal
import string
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

from assay.core import budget as cost_budget
from assay.core import cache_root, proc, scratch, testing, x86level
from assay.core import meter as cost_meter
from assay.core import record as cost_record
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.loop import readset
from assay.loop import teststep as test_launcher

# The variable that names the build directory of the test: its level probe and its file of needs.  Only the ctest of
# the build sets it (test_launcher_self_test of test/CMakeLists.txt).  A run with no variable, such as a run of `guard
# selftest` by hand, has no build of the test, so the cases that read the build skip with NO_BUILD_REASON.  A variable
# that names a build with no level probe fails, because each configured build makes the probe.
BUILD_VARIABLE = "ASSAY_TEST_BUILD_DIR"
NO_BUILD_REASON = (
    f"{BUILD_VARIABLE} is not set, so this run is outside the ctest of a build and has no build of the test.  The "
    f"test test_launcher_self_test of each build sets it"
)
# The planted count of the cases of the verdicts of step-cost, in G user instructions, above their limit of 1 G.
GIVEN_COUNT_G = 10


class Planted:
    """A scratch build directory with planted tests, a planted registry and planted ledgers."""

    def __init__(self, root: Path) -> None:
        """Make the build directory, its planted tests, and the directory of the ledgers in `root`."""
        self.root = root
        self.build = root / "build"
        (self.build / "test").mkdir(parents=True)
        (self.build / cost_meter.KIND_FILE).write_text("x86_64-debug-asan\n")
        self.ledgers = root / "ledgers"
        self.ledgers.mkdir()
        self.table = root / "registry.txt"
        self.program = self.plant_test("test_planted", '#!/bin/sh\nexit "${1:-0}"\n')
        self.killer = self.plant_test("test_killed", "#!/bin/sh\nkill -TERM $$\n")
        self.hard_killer = self.plant_test("test_hard_killed", "#!/bin/sh\nkill -KILL $$\n")
        # A planted emulator that is not in the build directory, as qemu-aarch64-static is.  It drops its two options
        # and runs the program (the emulator of the launcher).
        self.emulator = root / "emulator"
        self.emulator.write_text('#!/bin/sh\nshift 2\nexec "$@"\n')
        self.emulator.chmod(0o755)
        # The launcher as ctest starts it: the master loop with the subcommand test-step.
        self.launcher = [sys.executable, "-S", cost_meter.LOOP_MASTER, "test-step"]

    def plant_test(self, name: str, text: str) -> Path:
        """Write one planted test program in the directory test of the build directory, and return its path."""
        path = self.build / "test" / name
        path.write_text(text)
        path.chmod(0o755)
        return path

    def budget(self, memory_limit: float, instruction_limit: float | None = None) -> None:
        """Write the planted registry with the limit of the kind test of each rule.

        With no `instruction_limit`, the registry has no rule step-cost, and no rule judges a count.
        """
        memory = {"compile": 4, "link": 1, "test": memory_limit}
        rules = [rule_registry.measured_rule("step-memory", memory, "GB", "the peak memory")]
        if instruction_limit is not None:
            cost = {"compile": 110, "fixture": 45, "test": instruction_limit}
            rules.append(rule_registry.measured_rule("step-cost", cost, "G", "the instructions"))
        self.table.write_text(rule_registry.planted(rules))

    def ledger(self, row: str, text: str) -> None:
        """Write the planted ledger of one rule, or remove it for an empty text."""
        # A ledger with no row has no file (assay.core.ledger).
        path = Path(cost_meter.ledger_file(row, str(self.ledgers)))
        if text:
            path.write_text(f"# a planted ledger\nformat 1\nrule {row}\n{text}")
        else:
            path.unlink(missing_ok=True)

    def _environment_of(self, extra: dict[str, str]) -> dict[str, str]:
        """Return the environment of one run of the launcher, with the planted registry and ledgers."""
        # A case for a CI runner or for kept cores sets the variable itself.  Each verdict is then the same in each
        # environment.
        environment = proc.environment(
            {
                test_launcher.REGISTRY_ENV: str(self.table),
                test_launcher.LEDGERS_ENV: str(self.ledgers),
            }
        )
        environment.pop(cost_meter.GITHUB_ACTIONS_ENV, None)
        environment.pop(test_launcher.CORES_ENV, None)
        environment.update(extra)
        return environment

    def launch(self, target: Path, *args: str, **extra: str) -> tuple[int, str]:
        """Run the launcher on one planted executable test, and return its exit code and its standard error."""
        done = proc.run(
            proc.Command(
                [*self.launcher, str(target), *args],
                timeout_s=proc.TOOL_S,
                env=self._environment_of(extra),
            )
        )
        return done.exit, done.err

    def launch_for_wait_status(self, target: Path, **extra: str) -> int:
        """Run the launcher on one planted test, and return the wait status, which holds the core dump bit."""
        done = proc.run(
            proc.Command(
                [*self.launcher, str(target)],
                timeout_s=proc.TOOL_S,
                env=self._environment_of(extra),
                stdout=self.root / "wait-status.log",
                stderr=proc.Output.MERGE,
            )
        )
        return done.wait_status

    def launch_script(self, name: str, *command: str, **extra: str) -> tuple[int, str]:
        """Run the launcher on a script test as crucible_script_test() registers it: a program of PATH, with --name."""
        done = proc.run(
            proc.Command(
                [
                    *self.launcher,
                    "--build-dir",
                    str(self.build),
                    "--name",
                    name,
                    *command,
                ],
                timeout_s=proc.TOOL_S,
                env=self._environment_of(extra),
            )
        )
        return done.exit, done.err

    def plant_host_level(self, level: int, request: str = "") -> None:
        """Write the cache of the level of the host of the build with the boot id of this kernel (the level of a host)."""
        key = f"{x86level.boot_id()} {request or '-'}"
        (self.build / x86level.CACHE_FILE).write_text(f"{key} {level}\n", encoding="ascii")

    def level_cases(self, expect: testing.Expect) -> None:
        """Check the skip of a test whose need is above a planted host, before its program starts (the level)."""
        self.budget(2000)
        marker = self.root / "started"
        program = self.plant_test("test_leveled", f'#!/bin/sh\ntouch "{marker}"\nexit 0\n')
        launch = [*self.launcher, "--build-dir", str(self.build)]
        environment = self._environment_of({})
        environment.pop(x86level.REQUEST_VARIABLE, None)

        def run(*words: str, **extra: str) -> tuple[int, str]:
            """Run the launcher with the words before the program, and return its exit and its standard error."""
            marker.unlink(missing_ok=True)
            done = proc.run(
                proc.Command(
                    [*launch, *words, str(program)],
                    timeout_s=proc.TOOL_S,
                    env={**environment, **extra},
                )
            )
            return done.exit, done.err

        if not x86level.is_x86_64():
            status, _ = run("--x86-level", "v4")
            expect(
                "a host other than x86_64 runs a test with each need",
                status == 0 and marker.exists(),
            )
            return
        self.plant_host_level(2)
        status, said = run("--x86-level", "v3")
        expect(
            "a planted host of v2 skips a test that needs v3 with the skip code, before its program starts, and the "
            "line names the level of the host and the need",
            status == x86level.SKIP_CODE
            and not marker.exists()
            and "the host runs the x86-64 level v2" in said
            and "the test test_leveled needs the level v3" in said,
        )
        expect("a skip writes no record of the test", not self._record_of("test_leveled"))
        status, _ = run("--x86-level", "v1,,v2")
        expect(
            "a need at or below the planted host runs the test, and the need is the highest item",
            status == 0 and marker.exists(),
        )
        status, said = run("--x86-level", "v5")
        expect(
            "a need that is no level is a usage error, and the test does not start",
            status == 2 and not marker.exists() and "'v5'" in said,
        )
        status, said = run("--x86-level", "v3", **{x86level.REQUEST_VARIABLE: "v3"})
        expect(
            "a request with no entry in the cache reads the level probe of the build, and a build with no probe fails "
            "the test with the reason, and the test does not start",
            status == 1 and not marker.exists() and x86level.PROBE_LIBRARY in said,
        )
        if not os.environ.get(BUILD_VARIABLE):
            expect(f"skip the cases of the level probe of the build: {NO_BUILD_REASON}", True)
            return
        probe = Path(os.environ[BUILD_VARIABLE]) / x86level.PROBE_DIRECTORY / x86level.PROBE_LIBRARY
        if not probe.is_file():
            expect(f"{BUILD_VARIABLE} names a build with the level probe {x86level.PROBE_LIBRARY}", False)
            return
        (self.build / x86level.PROBE_DIRECTORY).mkdir(exist_ok=True)
        (self.build / x86level.PROBE_DIRECTORY / x86level.PROBE_LIBRARY).write_bytes(probe.read_bytes())
        (self.build / x86level.CACHE_FILE).unlink()
        status, said = run("--x86-level", "v2", **{x86level.REQUEST_VARIABLE: "v1"})
        cached = (self.build / x86level.CACHE_FILE).read_text(encoding="ascii").split()
        expect(
            "the level probe of the build gives the level of the request v1, a test that needs v2 skips, and the "
            "launcher keeps the level in the cache with the boot id and the request",
            status == x86level.SKIP_CODE
            and not marker.exists()
            and "which the request CRUCIBLE_ISA_LEVEL=v1 gives" in said
            and cached == [x86level.boot_id(), "v1", "1"],
        )
        host = x86level.probe_level(self.build / x86level.PROBE_DIRECTORY / x86level.PROBE_LIBRARY, "")
        status, _ = run("--x86-level", f"v{host}")
        expect(
            f"the probe gives the level v{host} of this host, and a test that needs it runs",
            status == 0 and marker.exists(),
        )

    def _record_of(self, name: str) -> dict[str, object]:
        """Return the record of one test of the build directory, or no field when the test has no record."""
        try:
            found: object = json.loads(Path(cost_record.test_record_file(self.build, name)).read_text())
        except FileNotFoundError:
            return {}
        return found if isinstance(found, dict) else {}

    def status_cases(self, expect: testing.Expect) -> None:
        """Check that the status and the signal of a test go through, and the record of the test."""
        self.ledger("step-memory", "")
        self.budget(2000)
        for code in ("0", "1", "3"):
            status, said = self.launch(self.program, code)
            expect(
                f"the status {code} of the test goes through, with no finding",
                status == int(code) and "[step-" not in said,
            )
        record = self._record_of("test_planted")
        expect(
            "the record names the test, its step, its result, its program and its cost, in the directory "
            "test-records of the build directory that holds the program",
            record["step"] == "test"
            and record["test"] == "test_planted"
            and record["result"] == "failed"
            and record["exit"] == 3
            and record["command"] == str(self.program)
            and isinstance(record["cost"], dict)
            and record["cost"]["wall_s"] >= 0,
        )
        status, _ = self.launch(self.killer)
        expect("a test that a signal stops ends on the same signal", status == -15)
        status, said = self.launch(self.hard_killer)
        hard_record = self._record_of("test_hard_killed")
        expect(
            "a test that SIGKILL stops ends the launcher on SIGKILL with no traceback, and the record gives the signal",
            status == -signal.SIGKILL
            and "Traceback" not in said
            and hard_record.get("exit") == -signal.SIGKILL
            and hard_record.get("result") == "failed",
        )

    def script_cases(self, expect: testing.Expect) -> None:
        """Check a script test, the usage errors, and the characters of a test name."""
        self.budget(2000)
        launched = test_launcher.LAUNCHED_ENV
        status, said = self.launch_script("planted_script", "sh", "-c", f'test "${launched}" = planted_script')
        record = self._record_of("planted_script")
        expect(
            "a script test runs a program of PATH, gets the name of the test in the environment, and has a record "
            "with its name and its program",
            status == 0
            and record["test"] == "planted_script"
            and record["command"] == "sh"
            and record["result"] == "passed",
        )
        traced = test_launcher.TRACED_ENV
        status, _ = self.launch_script("planted_traced", "sh", "-c", f'test "${traced}" = 1')
        expect(
            "a script test that the launcher plans to trace gets the mark of a traced run",
            status == 0,
        )
        status, _ = self.launch_script("planted_untraced", "--trace", "never", "sh", "-c", f'test -z "${traced}"')
        expect(
            "a script test with --trace never gets no mark of a traced run, and the launcher writes no read set of it",
            status == 0 and not Path(readset.read_set_file(self.build, "planted_untraced")).exists(),
        )
        usage_errors = (
            ("an option with no value", ["--name"]),
            ("an option two times", ["--name", "a", "--name", "b", "sh"]),
            ("no program", ["--build-dir", str(self.build)]),
            (
                "the option of a self-test, which the launcher does not have",
                ["--self-test"],
            ),
            ("a value of --trace that is not never", ["--trace", "sometimes", "sh"]),
        )
        for label, words in usage_errors:
            done = proc.run(
                proc.Command(
                    [*self.launcher, *words],
                    timeout_s=proc.TOOL_S,
                    env=self._environment_of({}),
                )
            )
            expect(
                f"a usage error gives status 2: {label}",
                done.exit == 2 and "usage:" in done.err,
            )
        status, said = self.launch_script("planted/script", "sh", "-c", "exit 0")
        expect(
            "a test name that is not a writer key gives status 2",
            status == 2 and "is not a word" in said,
        )
        dotted = self.plant_test("test_planted.sh", "#!/bin/sh\nexit 0\n")
        status, said = self.launch(dotted)
        record = self._record_of("test_planted.sh")
        expect(
            "a program whose file name holds a dot runs as a test of that name, with its record",
            status == 0 and record.get("test") == "test_planted.sh" and record.get("result") == "passed",
        )
        writer_keys = ("a", "Z_9", "neg_x-y", "_a", "a.b", "run.sh")
        refused_keys = ("", "-a", ".a", "a/b", "a b")
        expect(
            "is_test_name agrees with WRITER_KEY of utils/assay/core/report.py",
            all(
                test_launcher.is_test_name(key) == bool(check_report.WRITER_KEY.fullmatch(key))
                for key in (*writer_keys, *refused_keys)
            )
            and frozenset(string.ascii_letters + string.digits + "_.-") == test_launcher.NAME_CHARACTERS,
        )

    def cpu_limit_cases(self, expect: testing.Expect) -> None:
        """Check the CPU limit of a test: a script test gets TEST_CPU_LIMIT_S for each process, a program of the build none.

        Each test compares its own `ulimit -t` with the limit that it must have, and its status gives the verdict.  The
        limit of a program of the build is the limit of this process, because the launcher sets none for it.  A run of
        this test by the launcher has the limit of a script test already, and the limit of a script test is then the
        smaller of the two.
        """
        import resource

        self.budget(2000)
        soft, hard = resource.getrlimit(resource.RLIMIT_CPU)
        inherited = "unlimited" if soft == resource.RLIM_INFINITY else str(soft)
        limit = test_launcher.TEST_CPU_LIMIT_S
        if hard != resource.RLIM_INFINITY:
            limit = min(limit, hard)
        status, said = self.launch_script("planted_limited", "sh", "-c", f'test "$(ulimit -t)" = {limit}')
        expect(
            f"a script test and each of its processes run with the CPU limit of {limit} s: status {status} {said}",
            status == 0,
        )
        limit_s = test_launcher.TEST_CPU_LIMIT_S
        part_s = limit_s * cost_meter.LIMIT_CLOCK_PART
        runs = {
            "many": cost_meter.Measurement(1, part_s, part_s, 42.0, 1, 0.0, 0.0, limit_s),
            "short": cost_meter.Measurement(1, 1.0, 0.0, 1.0, 1, 0.0, 0.0, limit_s),
            "passed": cost_meter.Measurement(0, part_s, part_s, 42.0, 1, 0.0, 0.0, limit_s),
            "unlimited": cost_meter.Measurement(1, part_s, part_s, 42.0, 1, 0.0, 0.0, None),
        }
        lines = {name: test_launcher.limit_line("planted_many", run) for name, run in runs.items()}
        expect(
            f"a failed test whose processes used at least the part of the limit together gives a line that states the "
            f"sum and the limit of each process, and that claims no stop of one: {lines['many']}",
            lines["many"] is not None
            and f"{2 * part_s:.0f} s of CPU time in all of its processes together" in lines["many"]
            and f"a limit of {limit_s} s" in lines["many"]
            and "can have stopped one of them" in lines["many"]
            and "the kernel stopped" not in lines["many"],
        )
        expect(
            f"a short failure, a test that passed, and a test with no limit give no line: {lines}",
            lines["short"] is None and lines["passed"] is None and lines["unlimited"] is None,
        )
        built = self.plant_test("test_planted_unlimited", f'#!/bin/sh\ntest "$(ulimit -t)" = {inherited}\n')
        status, said = self.launch(built)
        expect(
            f"a program of the build gets no CPU limit from the launcher, because a test that waits in a loop runs more "
            f"on a busy host, so it keeps the limit {inherited} of its caller: status {status} {said}",
            status == 0,
        )
        # With the option, a program of the build has a limit, and one that never ends comes to it.
        limited = self.plant_test("test_planted_cpu_limit", '#!/bin/sh\ntest "$(ulimit -t)" = 7\n')
        endless = self.plant_test("test_planted_endless", "#!/bin/sh\nwhile :; do :; done\n")
        ends = {
            words: proc.run(
                proc.Command(
                    [*self.launcher, "--cpu-limit", *words], timeout_s=proc.TOOL_S, env=self._environment_of({})
                )
            )
            for words in (("7", str(limited)), ("1", str(endless)), ("0", str(limited)), ("ten", str(limited)))
        }
        in_limit, past_limit, zero, word = ends.values()
        expect(
            f"a program of the build with --cpu-limit 7 runs with that limit: status {in_limit.exit} {in_limit.err}",
            in_limit.exit == 0,
        )
        expect(
            f"a program that never ends is red at its limit of CPU time, and a line names the limit: status "
            f"{past_limit.exit} {past_limit.err}",
            past_limit.exit != 0 and "a limit of 1 s" in past_limit.err,
        )
        expect(
            f"a value of --cpu-limit that is no positive count is a usage error that names the value: {zero.err} {word.err}",
            zero.exit == word.exit == 2
            and "--cpu-limit '0' is not a positive count" in zero.err
            and "--cpu-limit 'ten' is not a positive count" in word.err,
        )

    def launch_emulated(self, words: str, target: Path, *args: str) -> tuple[int, str]:
        """Run the launcher on one planted test behind the planted emulator, as CMake starts a test of a cross build.

        CMake puts the emulator and its two options after the launcher and before the program (the emulator).
        """
        done = proc.run(
            proc.Command(
                [
                    *self.launcher,
                    "--build-dir",
                    str(self.build),
                    "--emulator-words",
                    words,
                    str(self.emulator),
                    "-L",
                    "/planted/sysroot",
                    str(target),
                    *args,
                ],
                timeout_s=proc.TOOL_S,
                env=self._environment_of({}),
            )
        )
        return done.exit, done.err

    def emulator_cases(self, expect: testing.Expect) -> None:
        """Check that two tests behind one emulator get two records, each named after its program (the emulator)."""
        self.budget(2000)
        first = self.plant_test("test_emulated_first", '#!/bin/sh\nexit "${1:-0}"\n')
        second = self.plant_test("test_emulated_second", '#!/bin/sh\nexit "${1:-0}"\n')
        first_status, _ = self.launch_emulated("3", first)
        second_status, _ = self.launch_emulated("3", second, "3")
        first_record, second_record = (
            self._record_of("test_emulated_first"),
            self._record_of("test_emulated_second"),
        )
        expect(
            "two tests behind one emulator run through it, and each gets a record of its own, with the name and the "
            "path of its program",
            (first_status, second_status) == (0, 3)
            and (first_record.get("result"), first_record.get("command")) == ("passed", str(first))
            and (second_record.get("exit"), second_record.get("command")) == (3, str(second))
            and self._record_of(self.emulator.name) == {},
        )
        for words, label in (
            ("4", "a count that leaves no program"),
            ("x", "a word that is not a count"),
        ):
            status, said = self.launch_emulated(words, first)
            expect(
                f"--emulator-words with {label} is a usage error",
                status == 2 and f"--emulator-words {words!r} is not a count" in said,
            )

    def emulated_count_cases(self, expect: testing.Expect) -> None:
        """Check that the launcher judges no instruction count of a test behind an emulator (the emulator).

        The count of such a run holds the instructions of the emulator, so the run fails no row and no limit of the
        kind test of step-cost, and its record keeps no count.  The peak memory of the run stays judged.
        """
        self.ledger("step-memory", "")
        self.ledger("step-cost", "")
        if not cost_meter.host_gives_counter():
            expect("skip the cases of the count of an emulated test (this host: no counter)", True)
            return
        worker = self.plant_test(
            "test_emulated_working",
            f"#!{sys.executable} -S\ntotal = 0\nfor index in range(2_000_000):\n    total += index\n",
        )
        self.budget(2000, 0.0002)
        status, said = self.launch(worker)
        expect(
            "the test runs above the limit of the kind test of step-cost with no emulator, and fails",
            status == 1 and ": error: [step-cost] " in said,
        )
        status, said = self.launch_emulated("3", worker)
        expect(
            "the same test behind an emulator passes with no finding of step-cost, and one line names the emulator "
            "and the reason",
            status == 0
            and "[step-cost]" not in said
            and f"behind the emulator {self.emulator.name}" in said
            and "instructions of the emulator" in said,
        )
        record = self._record_of("test_emulated_working")
        expect(
            "the record of the test behind an emulator keeps no instruction count, so a write of the ledger reads none",
            record.get("result") == "passed" and self._count_of("test_emulated_working") is None,
        )
        self.budget(0, 0.0002)
        status, said = self.launch_emulated("3", worker)
        expect(
            "a test behind an emulator above the memory limit still fails on step-memory",
            status == 1 and ": error: [step-memory] " in said and "[step-cost]" not in said,
        )

    def environment_cases(self, expect: testing.Expect) -> None:
        """Check that a test runs in the clean environment of the launcher (the environment)."""
        self.budget(2000)
        search = test_launcher.search_path(os.environ.get("PATH", ""))
        check = (
            'test -z "${LD_LIBRARY_PATH+set}" && test -z "${PLANTED_HOST+set}" && test "$CRUCIBLE_PLANTED" = kept '
            f'&& test "$LANG" = C.UTF-8 && test "$TZ" = UTC && test "$PATH" = "{search}"'
        )
        status, _ = self.launch_script(
            "planted_environment",
            "sh",
            "-c",
            check,
            LD_LIBRARY_PATH="/opt/lib:",
            PLANTED_HOST="1",
            CRUCIBLE_PLANTED="kept",
            LANG="ru_RU.UTF-8",
            TZ="Europe/Moscow",
            PATH=f"{search}::relative/bin",
        )
        expect(
            "the test gets the kept variables, the locale and the time zone of the launcher, the clean PATH, and no "
            "other variable",
            status == 0,
        )
        makeflags = "-j4 --jobserver-auth=fifo:/tmp/planted.fifo"
        given = cost_meter.TEST_JOBSERVER_ENV
        status, _ = self.launch_script(
            "planted_jobserver",
            "sh",
            "-c",
            f'test -z "${{MAKEFLAGS+set}}" && test "${given}" = "{makeflags}"',
            MAKEFLAGS=makeflags,
        )
        expect(
            "the test gets no MAKEFLAGS, and it gets the value of MAKEFLAGS of the launcher as the jobserver of a test",
            status == 0,
        )
        pad = test_launcher.HEAP_PAD_ENV
        status, _ = self.launch_script("planted_heap_pad", "sh", "-c", f'test -z "${{{pad}+set}}"', **{pad: "4080"})
        expect("the test gets no heap pad variable, because the launcher gives the pad as an argument", status == 0)
        tunables = cost_meter.TUNABLES_ENV
        status, _ = self.launch_script(
            "planted_plain_heap", "sh", "-c", f'test -z "${{{tunables}+set}}"', **{tunables: "glibc.malloc.perturb=1"}
        )
        expect("a test gets no settings of glibc, also when the launcher has some", status == 0)
        kept = ("--heap", test_launcher.HEAP_KEPT)
        status, _ = self.launch_script(
            "planted_kept_heap", *kept, "sh", "-c", f'test "${tunables}" = "{test_launcher.KEPT_HEAP}"'
        )
        expect("with --heap kept, the test gets the settings of the kept heap", status == 0)
        status, err = self.launch_script("planted_other_heap", "--heap", "other", "true")
        expect(
            "--heap with a value other than kept is a usage error that names the value",
            status == 2 and "--heap takes the value kept, and it got 'other'" in err,
        )
        # The registrations of OpenMP of an ended process, and of this process, which runs and loads no OpenMP.
        ended, live = (
            Path(scratch.SHARED_MEMORY, f"{scratch.REGISTRATION_LABEL}{pid}_{os.getuid()}")
            for pid in (ended_pid(), os.getpid())
        )
        try:
            ended.touch()
            live.touch()
            status, _ = self.launch_script("planted_swept", *kept, "sh", "-c", f"test ! -e {ended} && test -e {live}")
            expect(
                "a test of PyTorch starts with no registration of an ended process, and a live one stays", status == 0
            )
        finally:
            ended.unlink(missing_ok=True)
            live.unlink(missing_ok=True)

    def reserved_cases(self, expect: testing.Expect) -> None:
        """Check the reserved arguments at the end of the command of a test that the build made, and of no other."""
        self.budget(2000)
        echo = self.build / "test" / "test_reserved_echo"
        echo.write_bytes(Path("/usr/bin/echo").read_bytes())
        echo.chmod(0o755)
        printed = self.root / "reserved.log"
        done = proc.run(
            proc.Command(
                [*self.launcher, str(echo), "first"],
                timeout_s=proc.TOOL_S,
                env=self._environment_of({test_launcher.HEAP_PAD_ENV: "4080"}),
                stdout=printed,
                stderr=proc.Output.MERGE,
            )
        )
        words = printed.read_text(encoding="utf-8").split()
        expect(
            "a test of the build gets its argument, then the temporary directory of its run and the heap pad",
            done.exit == 0
            and len(words) == 3
            and words[0] == "first"
            and words[1].startswith(test_launcher.TEMPORARY_DIRECTORY_ARGUMENT + "/")
            and words[2] == test_launcher.HEAP_PAD_ARGUMENT + "4080",
        )
        status, _ = self.launch_script(
            "planted_no_reserved", "sh", "-c", 'test "$#" = 0', **{test_launcher.HEAP_PAD_ENV: "4080"}
        )
        expect("a script, which the build did not make, gets no reserved argument", status == 0)
        expect(
            "a shell script of the build is no ELF file, so it gets no reserved argument",
            test_launcher.reserved_arguments(str(self.program), str(self.build), "/tmp", "16") == [],
        )
        expect(
            "a test of the build with no TMPDIR and no heap pad gets no reserved argument",
            test_launcher.reserved_arguments(str(echo), str(self.build), None, None) == [],
        )

    def scratch_cases(self, expect: testing.Expect) -> None:
        """Check that each test gets a temporary directory of its own, and that no end of a test leaves it."""
        self.budget(2000)
        host_tmp = self.root / "host-tmp"
        host_tmp.mkdir()
        label = scratch.TEST_LABEL
        left = host_tmp / f"{scratch.owned_prefix(label, ended_pid())}left"
        left.mkdir()
        (left / "file").write_text("x", encoding="utf-8")
        check = (
            f'case "$TMPDIR" in {host_tmp}/{label}-*) ;; *) exit 3 ;; esac '
            '&& test -d "$TMPDIR" && mkdir "$TMPDIR/inner" && echo x > "$TMPDIR/inner/file"'
        )
        status, _ = self.launch_script("planted_scratch", "sh", "-c", check, TMPDIR=str(host_tmp))
        expect("the test gets a new directory of the label in the TMPDIR of the launcher as its TMPDIR", status == 0)
        expect(
            "the launcher removes the directory of a launcher that ended, and the directory of the test",
            list(host_tmp.iterdir()) == [],
        )
        status, _ = self.launch_script(
            "planted_scratch_killed", "sh", "-c", 'echo x > "$TMPDIR/file" && kill -9 $$', TMPDIR=str(host_tmp)
        )
        expect("a test that SIGKILL ended fails", status != 0)
        expect("a test that SIGKILL ended leaves no directory", list(host_tmp.iterdir()) == [])
        keep = ("--tmpdir", test_launcher.TMPDIR_KEEP)
        status, _ = self.launch_script(
            "planted_kept_tmpdir", *keep, "sh", "-c", f'test "$TMPDIR" = "{host_tmp}"', TMPDIR=str(host_tmp)
        )
        expect("with --tmpdir keep, the test keeps the TMPDIR of the launcher", status == 0)
        expect("with --tmpdir keep, the launcher makes no directory", list(host_tmp.iterdir()) == [])
        status, err = self.launch_script("planted_other_tmpdir", "--tmpdir", "other", "true", TMPDIR=str(host_tmp))
        expect(
            "--tmpdir with a value other than keep is a usage error that names the value",
            status == 2 and "--tmpdir takes the value keep, and it got 'other'" in err,
        )

    def host_profile_cases(self, expect: testing.Expect) -> None:
        """Check that each test gets an empty directory of host profiles in the build, and never the one of the user."""
        self.budget(2000)
        user_cache = self.root / "user-cache"
        user_profiles = user_cache / "crucible" / "host-profiles"
        user_profiles.mkdir(parents=True)
        (user_profiles / "host-0000000000000000.profile").write_text("crucible-host-profile 2\n", encoding="utf-8")
        shell_profiles = self.root / "shell-profiles"
        shell_profiles.mkdir()
        # A launch of the same test that runs at the same time, and a launch that a signal ended.
        profiles = self.build / test_launcher.HOST_PROFILES_DIR
        label = scratch.TEST_LABEL
        live = profiles / f"{scratch.owned_prefix(label)}live" / "planted_profiles"
        live.mkdir(parents=True)
        (live / "host-live.profile").write_text("x", encoding="utf-8")
        left = profiles / f"{scratch.owned_prefix(label, ended_pid())}left" / "planted_profiles"
        left.mkdir(parents=True)
        variable = test_launcher.HOST_PROFILES_ENV
        seen = [self.root / "seen-first", self.root / "seen-second"]
        check = (
            f'case "${variable}" in {profiles}/{label}-*-*/planted_profiles) ;; *) exit 3 ;; esac '
            f'&& test -d "${variable}" && test -z "$(ls -A "${variable}")"'
        )
        environment = {variable: str(shell_profiles), cache_root.HOME_VARIABLE: str(user_cache)}
        for path in seen:
            write = f'{check} && echo x > "${variable}/host-planted.profile" && echo "${variable}" > "{path}"'
            status, _ = self.launch_script("planted_profiles", "sh", "-c", write, **environment)
            expect(
                "a launch gets an empty directory of its own under BUILD/test-host-profiles in place of the directory "
                "of the shell, while XDG_CACHE_HOME holds a profile of the user",
                status == 0,
            )
        first, second = (path.read_text(encoding="utf-8") for path in seen)
        expect("two launches of one test get two directories", first != second)
        expect(
            "a launch removes its own directory and the directory of an ended launcher, and keeps the directory of a "
            "launch that runs",
            sorted(entry.name for entry in profiles.iterdir()) == [live.parent.name]
            and (live / "host-live.profile").exists(),
        )
        expect(
            "the directory of the shell and the profiles of the user stay as they were",
            list(shell_profiles.iterdir()) == [] and len(list(user_profiles.iterdir())) == 1,
        )
        status, _ = self.launch_script(
            "planted_profile_cache", "sh", "-c", f'test "${cache_root.HOME_VARIABLE}" = "{user_cache}"', **environment
        )
        expect("the test keeps the XDG_CACHE_HOME of the launcher, so the caches of the tools stay", status == 0)
        key = dict(test_launcher.canonical_environment({**environment, "PATH": "/usr/bin"}))
        expect("the directory of host profiles of the shell is in no key", variable not in key)

    def limit_cases(self, expect: testing.Expect) -> None:
        """Check the limit of the kind test of step-memory, also on a CI runner."""
        program = self.program
        self.budget(2000)
        status, said = self.launch(program)
        expect(
            "a test at or below the limit passes with no line",
            status == 0 and "[step-" not in said,
        )

        self.budget(0)
        status, said = self.launch(program)
        expect(
            "a passed test above the memory limit of the kind test fails, with an error line that names its program",
            status == 1 and f"{program}:0: error: [step-memory] " in said and "no row of the kind test" in said,
        )
        record = self._record_of("test_planted")
        expect(
            "the record of the failed test says rejected",
            record["result"] == "rejected",
        )
        status, said = self.launch_script("planted_script", "sh", "-c", "exit 0")
        expect(
            "a passed script test above the memory limit fails, with an error line that names its record",
            status == 1
            and f"{cost_record.test_record_file(self.build, 'planted_script')}:0: error: [step-memory] " in said
            and self._record_of("planted_script")["result"] == "rejected",
        )
        status, said = self.launch(program, "3")
        expect(
            "a test that failed keeps its status above the limit",
            status == 3 and ": error: [step-memory] " in said,
        )
        status, said = self.launch(program, GITHUB_ACTIONS="true")
        expect(
            "on a CI runner, a passed test above the memory limit still fails",
            status == 1 and ": error: [step-memory] " in said,
        )

    def _count_of(self, name: str) -> object:
        """Return the instruction count of the record of one test, or None when the record holds no count."""
        cost = self._record_of(name).get("cost")
        return cost.get(cost_record.TEST_COUNT_KEY) if isinstance(cost, dict) else None

    def count_cases(self, expect: testing.Expect) -> None:
        """Check the kind test of step-cost (the measured rules).

        A planted test that does more work than the limit, or than its row keeps, fails.  A run with no count, as on a
        host with no accurate counter, has no judge of its instructions.

        A count is exact or absent (assay.core.meter, the instruction count).  On a loaded host the kernel can share
        the hardware counter of a run with other counters, and that run then has no count, even on a host that gives
        a counter.  So each case of a launched run judges by the record of that run: a run with an exact count must
        get the verdict of the rule, and a run with no count must pass with no line.  The verdicts of the rule at a
        fixed count come from judge() with a planted measurement, which no load changes (count_verdict_cases()).

        A lost count (assay.core.meter) is lower than the work of its run, also under the limit.  So the case of the
        limit repeats its run until a count is above the limit, STABLE_COUNT_RUNS runs at most.  A loss only lowers a
        count, so a launcher that does not judge the count fails the case on each run.
        """
        self.ledger("step-memory", "")
        self.ledger("step-cost", "")
        host_counts = cost_meter.host_gives_counter()
        on_host = f"(this host: {'a counter' if host_counts else 'no counter'})"
        worker = self.plant_test(
            "test_working",
            f"#!{sys.executable} -S\ntotal = 0\nfor index in range(2_000_000):\n    total += index\n",
        )
        self.budget(2000, 0.0002)
        status, said = self.launch(worker, **{cost_meter.INSTRUCTIONS_ENV: "0"})
        expect(
            f"a run with {cost_meter.INSTRUCTIONS_ENV}=0 has no count and no judge of its instructions, and it passes",
            status == 0 and "[step-cost]" not in said and self._count_of("test_working") is None,
        )
        status, said = self.launch_script("test_uncounted", "--count", test_launcher.COUNT_NEVER, str(worker))
        expect(
            "with --count never, a test above the limit has no count and no judge of its instructions, and it passes",
            status == 0 and "[step-cost]" not in said and self._count_of("test_uncounted") is None,
        )
        status, said = self.launch_script("test_other_count", "--count", "other", "true")
        expect(
            "--count with a value other than never is a usage error that names the value",
            status == 2 and "--count takes the value never, and it got 'other'" in said,
        )
        self.budget(2000)
        status, said = self.launch(worker)
        count = self._count_of("test_working")
        expect(
            f"a registry with no rule step-cost judges no count, and the record keeps an exact count or none {on_host}",
            status == 0
            and "[step-cost]" not in said
            and ((count is None or (isinstance(count, int) and count > 0)) if host_counts else count is None),
        )
        limit_g = 0.0002
        self.budget(2000, limit_g)
        for _ in range(cost_meter.STABLE_COUNT_RUNS):
            status, said = self.launch(worker)
            measured = self._count_of("test_working")
            if not isinstance(measured, int) or measured > limit_g * test_launcher.GIGA:
                break
        if isinstance(measured, int):
            expect(
                "a passed test with an exact count above the limit of the kind test of step-cost fails, with an "
                "error line that gives its count",
                status == 1 and ": error: [step-cost] " in said and " G user instructions" in said,
            )
        else:
            expect(
                f"a passed test with no exact count has no judge of its instructions above the limit, and it passes "
                f"{on_host}",
                status == 0 and "[step-cost]" not in said,
            )
        self.ledger("step-cost", "")

    def count_verdict_cases(self, expect: testing.Expect) -> None:
        """Check the verdicts of the kind test of step-cost at a fixed count, which no load of the host changes.

        judge() gets a planted measurement of GIVEN_COUNT_G G user instructions above a limit of 1 G.
        """
        run = cost_meter.Measurement(0, 1.0, 0.0, 1.0, 1024, 1.0, 0.0, None, int(GIVEN_COUNT_G * test_launcher.GIGA))
        budget = {cost_budget.STEP_MEMORY: 2000.0, cost_budget.STEP_COST: 1.0}

        def judged(row: str) -> list[tuple[str, str]]:
            """Judge the planted run with one row of the ledger of step-cost, or with no row."""
            with tempfile.TemporaryDirectory(prefix="test-step-count-") as directory:
                Path(cost_meter.ledger_file(cost_budget.STEP_COST, directory)).write_text(
                    f"format 1\nrule step-cost\n{row}", encoding="utf-8"
                )
                return test_launcher.judge("test_working", "test/test_working", run, budget, directory)

        found = judged("")
        expect(
            f"a test of {GIVEN_COUNT_G} G above the limit of 1 G with no row fails, with a line that gives its count",
            [rule for rule, _ in found] == [cost_budget.STEP_COST]
            and f"ran {GIVEN_COUNT_G:.2f} G user instructions" in found[0][1],
        )
        kept = judged(f"- | test | {GIVEN_COUNT_G * 2} | test_working | a planted reason\n")
        expect("a ledger row keeps a test up to its kept value, with no finding", kept == [])
        risen = judged(f"- | test | {GIVEN_COUNT_G / 2} | test_working | a planted reason\n")
        expect(
            "a test that does more work than its row keeps fails again",
            [rule for rule, _ in risen] == [cost_budget.STEP_COST] and "more than the row" in risen[0][1],
        )
        uncounted = cost_meter.Measurement(0, 1.0, 0.0, 1.0, 1024, 1.0, 0.0, None, None)
        expect(
            "a run with no exact count gets no finding of step-cost, whatever its row",
            test_launcher.judge("test_working", "test/test_working", uncounted, budget) == [],
        )

    def ledger_cases(self, expect: testing.Expect) -> None:
        """Check the rows of a ledger, and a test that cannot start."""
        program = self.program
        self.budget(0)
        self.ledger("step-memory", "- | test | 0.05 | test_planted | a planted reason\n")
        status, said = self.launch(program)
        expect(
            "a ledger row of the kind test admits the test, with no line",
            status == 0 and "[step-" not in said,
        )
        self.ledger("step-memory", "- | compile | 0.05 | test_planted | a planted reason\n")
        status, said = self.launch(program)
        expect("a ledger row of the kind compile admits no test", status == 1)
        self.ledger(
            "step-memory",
            "- | x86_64-release | 0.05 | test_planted | a planted reason\n",
        )
        status, said = self.launch(program)
        expect(
            "a ledger row with a KIND that is no kind of the rule admits nothing",
            status == 1,
        )
        self.ledger(
            "step-memory",
            "@build/test/test_planted | test | 0.05 | - | a planted reason\n",
        )
        status, said = self.launch(program)
        expect("a ledger row that names a file and not a test admits nothing", status == 1)
        self.ledger("step-memory", "- | test | 0.000001 | test_planted | a planted reason\n")
        status, said = self.launch(program)
        expect(
            "a test over the kept value of its row with the noise of the unit fails again",
            status == 1 and ": error: [step-memory] " in said and "more than the row" in said,
        )
        (self.build / cost_meter.CONFIGURATION_FILE).write_text("x86_64-debug-asan-bench\n")
        self.ledger("step-memory", "- | test | 0.05 | test_planted | a row of each build\n")
        status, said = self.launch(program)
        expect(
            "a ledger row keeps the test of a build with options too",
            status == 0 and "[step-" not in said,
        )
        (self.build / cost_meter.CONFIGURATION_FILE).unlink()
        self.budget(2000)
        status, said = self.launch(program)
        expect(
            "a ledger row whose test stays at or under the limit passes the test with no finding, because a ledger "
            "fails only on a growth",
            status == 0 and "step-memory" not in said,
        )
        status, said = self.launch(self.root / "no-such-test")
        expect(
            "a test that cannot start gives status 127",
            status == 127 and "cannot start" in said,
        )

    def core_cases(self, expect: testing.Expect) -> None:
        """Check the core limit of a test, of a child of the test and of the launcher (CORE DUMPS of the launcher)."""
        # This process sets its own soft core limit to 0.  The limit that a test sees then tells the launcher apart
        # from the environment.  A core dump that the launcher does not stop goes to the handler of
        # kernel.core_pattern, which ignores a limit of 0.  At a hard limit of 0, no process can set 1 byte, and the
        # cases then check only the limit that the environment gives.
        self.budget(2000)
        cores_env, cores_keep = test_launcher.CORES_ENV, test_launcher.CORES_KEEP
        _, hard_core = resource.getrlimit(resource.RLIMIT_CORE)
        resource.setrlimit(resource.RLIMIT_CORE, (0, hard_core))
        can_stop = hard_core == resource.RLIM_INFINITY or hard_core >= test_launcher.NO_CORE_LIMIT_BYTES
        stopped = test_launcher.NO_CORE_LIMIT_BYTES if can_stop else 0
        shebang = f"#!{sys.executable} -S\n"
        limit_probe = self.plant_test(
            "test_core_limit",
            shebang + "import resource, sys\nsoft, hard = resource.getrlimit(resource.RLIMIT_CORE)\n"
            "print(f'core-limit {soft} {hard}', file=sys.stderr)\n",
        )
        child_probe = self.plant_test(
            "test_core_child",
            shebang + "import os, sys\nchild = os.fork()\nif child == 0:\n    os.abort()\n"
            "_, status = os.waitpid(child, 0)\n"
            "signal = os.WTERMSIG(status) if os.WIFSIGNALED(status) else 0\n"
            "print(f'child-core {int(os.WCOREDUMP(status))} signal {signal}', file=sys.stderr)\n",
        )
        # This planted test stops its own core dump.  Only the launcher can then write one.
        aborter = self.plant_test(
            "test_core_abort",
            shebang + "import os, resource\n_, hard = resource.getrlimit(resource.RLIMIT_CORE)\n"
            "if hard == resource.RLIM_INFINITY or hard >= 1:\n"
            "    resource.setrlimit(resource.RLIMIT_CORE, (1, hard))\nos.abort()\n",
        )
        status, said = self.launch(limit_probe)
        expect(
            "a test gets a soft core limit of 1 byte, and the hard core limit of the environment",
            status == 0 and f"core-limit {stopped} {hard_core}\n" in said and "loop test-step:" not in said,
        )
        status, said = self.launch(limit_probe, **{cores_env: cores_keep})
        expect(
            f"with {cores_env}={cores_keep}, a test keeps the core limit of the environment",
            status == 0 and f"core-limit 0 {hard_core}\n" in said and "loop test-step:" not in said,
        )
        status, said = self.launch(limit_probe, **{cores_env: "yes"})
        expect(
            f"another value of {cores_env} stops the core dumps, with a note",
            status == 0 and f"core-limit {stopped} {hard_core}\n" in said and f"only {cores_keep!r} keeps" in said,
        )
        status, said = self.launch(child_probe)
        expect(
            "a child of a test that aborts writes no core dump",
            status == 0 and f" signal {signal.SIGABRT.value}\n" in said and (not can_stop or "child-core 0 " in said),
        )
        for keep_label, extra in (
            ("", {}),
            (f", also with {cores_env}={cores_keep}", {cores_env: cores_keep}),
        ):
            wait_status = self.launch_for_wait_status(aborter, **extra)
            expect(
                f"a test that aborts ends the launcher on SIGABRT, and the launcher writes no core dump{keep_label}",
                os.WIFSIGNALED(wait_status)
                and os.WTERMSIG(wait_status) == signal.SIGABRT
                and (not can_stop or not os.WCOREDUMP(wait_status)),
            )


def fallen_row_cases(expect: testing.Expect) -> None:
    """Check that a run below the limit gives no finding for the row that keeps the test."""
    budget = {"step-memory": 1.5}
    run = cost_meter.Measurement(0, 0.1, 0.0, 0.2, 50 * 1024, 1.0, 0.0, None)
    with tempfile.TemporaryDirectory(prefix="test-step-rows-") as directory:
        Path(cost_meter.ledger_file("step-memory", directory)).write_text(
            "format 1\nrule step-memory\n- | test | 0.6 | test_planted | a planted row\n",
            encoding="utf-8",
        )
        measured = test_launcher.judge("test_planted", "test/test_planted", run, budget, directory)
    expect(
        "a run under the limit gives no finding for the row that keeps the test, because a ledger fails only on a "
        "growth",
        measured == [],
    )


def configured_row_cases(expect: testing.Expect) -> None:
    """Check that a row of a test with the PATH @CONFIGURATION keeps the test only in a build of that configuration."""
    budget = {"step-memory": 1.5}
    run = cost_meter.Measurement(0, 0.1, 0.0, 0.2, 2 * 1024 * 1024, 1.0, 0.0, None)
    with tempfile.TemporaryDirectory(prefix="test-step-configured-") as directory:
        Path(cost_meter.ledger_file("step-memory", directory)).write_text(
            "format 1\nrule step-memory\n@x86_64-debug-planted | test | 2.5 | test_heavy | a row of one build\n",
            encoding="utf-8",
        )
        build = Path(directory) / "build"
        build.mkdir()
        (build / cost_meter.CONFIGURATION_FILE).write_text("x86_64-debug-planted\n", encoding="utf-8")
        own = test_launcher.judge("test_heavy", "test/test_heavy", run, budget, directory, str(build))
        expect("a row of the configuration of the build keeps the test above the limit", own == [])
        (build / cost_meter.CONFIGURATION_FILE).write_text("x86_64-debug-other\n", encoding="utf-8")
        other = test_launcher.judge("test_heavy", "test/test_heavy", run, budget, directory, str(build))
        unnamed = test_launcher.judge("test_heavy", "test/test_heavy", run, budget, directory)
        expect(
            "a row of a different configuration keeps nothing, and a judge with no build reads only the rows of "
            "each build",
            [row for row, _ in other] == ["step-memory"] and [row for row, _ in unnamed] == ["step-memory"],
        )


def bench_scope_cases(expect: testing.Expect) -> None:
    """Check that a test of the directory bench of the build has no judge, and that each other test has one."""
    budget = {"step-memory": 1.5}
    run = cost_meter.Measurement(0, 0.1, 0.0, 0.2, 2 * 1024 * 1024, 1.0, 0.0, None)
    with tempfile.TemporaryDirectory(prefix="test-step-scope-") as directory:
        build = str(Path(directory) / "build")
        bench = test_launcher.program_item(f"{build}/bench/bench_heavy", build)
        expect(
            "program_item() gives the program relative to the build directory, and a program of PATH as it is",
            bench == "bench/bench_heavy" and test_launcher.program_item("python3", build) == "python3",
        )
        expect(
            "a test of the directory bench above the limit has no finding",
            test_launcher.judge("bench_heavy", bench, run, budget, directory) == [],
        )
        judged = test_launcher.judge("test_heavy", "test/test_heavy", run, budget, directory)
        expect(
            "a test of a different directory above the limit has an error",
            [row for row, _ in judged] == ["step-memory"],
        )
        outside = test_launcher.judge("test_away", "/elsewhere/bench/x", run, budget, directory)
        expect(
            "a program outside the build directory is judged, also in a directory with the name bench",
            [row for row, _ in outside] == ["step-memory"],
        )
    expect(
        "test_limits() gives the limit of the kind test of each rule of the launcher, and no other rule or kind",
        test_launcher.test_limits(
            {
                "step-memory": {"compile": 4, "test": 1.5},
                "step-cost": {"compile": 110},
                "other-rule": {"test": 2},
            }
        )
        == {"step-memory": 1.5},
    )


def version_unit_cases(expect: testing.Expect) -> None:
    """Check the files of the version of a command, and the change of the version with a change of one file."""
    with tempfile.TemporaryDirectory(prefix="test-step-version-") as directory:
        utils = Path(directory) / "utils"
        (utils / "bin").mkdir(parents=True)
        (utils / test_launcher.PACKAGE / "core").mkdir(parents=True)
        (utils / test_launcher.PACKAGE / "__pycache__").mkdir()
        master = utils / "bin" / "guard"
        master.write_text("# a planted master\n")
        module = utils / test_launcher.PACKAGE / "core" / "planted.py"
        module.write_text("SIZE = 1\n")
        cached = utils / test_launcher.PACKAGE / "__pycache__" / "planted.cpython-314.pyc"
        cached.write_bytes(b"planted")
        script = Path(directory) / "planted.cmake"
        script.write_text("# a planted script\n")
        command = [sys.executable, "-S", str(master), "selftest", f"-DSCRIPT={script}"]

        def version() -> str:
            """Return the version of the planted command."""
            return test_launcher.version_of(command, test_launcher.command_files(command))

        first = version()
        expect(
            "the version is 16 lowercase hexadecimal digits, and the same files give the same version",
            len(first) == 16 and set(first) <= set("0123456789abcdef") and version() == first,
        )
        expect(
            "the files of a master command are each module of the package, and not its byte code",
            str(module) in test_launcher.command_files(command)
            and str(cached) not in test_launcher.command_files(command),
        )
        doubled = [sys.executable, "-S", f"{utils}//bin/guard", "selftest"]
        expect(
            "a path of a master that is not in its normal form also gives each module of the package",
            str(module) in test_launcher.command_files(doubled),
        )
        cached.write_bytes(b"planted again")
        expect("a change of the byte code keeps the version", version() == first)
        module.write_text("SIZE = 22\n")
        second = version()
        expect(
            "a change of a module of the package changes the version of a master command",
            second != first,
        )
        script.write_text("# a planted script, changed\n")
        expect(
            "a change of the VALUE of a word NAME=VALUE changes the version",
            version() != second,
        )
        expect(
            "the words of the command go into the version",
            test_launcher.version_of(["a", "b"], []) != test_launcher.version_of(["a", "c"], []),
        )


def launched_cases(expect: testing.Expect) -> None:
    """Check the command that a test runs behind the launcher, which a reader of the tests of a build takes."""
    master = "/export/utils/bin/loop"
    launcher = [sys.executable, "-S", master, test_launcher.SUBCOMMAND]
    executable = ["/build/test/test_planted", "1"]
    expect(
        "an executable test runs its program behind the launcher",
        test_launcher.launched([*launcher, "--build-dir", "/build", *executable]) == executable,
    )
    expect(
        "a script test with a name runs its program behind the launcher",
        test_launcher.launched([*launcher, "--name", "planted", "python3", "check.py"]) == ["python3", "check.py"],
    )
    expect(
        "a command with no launcher is its own command",
        test_launcher.launched(executable) == executable,
    )
    expect(
        "a launcher with an option and no program gives its own command",
        test_launcher.launched([*launcher, "--name", "planted"]) == [*launcher, "--name", "planted"],
    )
    fixture = [
        sys.executable,
        "-S",
        master,
        "fixture",
        "/build",
        "neg.cpp",
        "neg",
        "regex",
    ]
    expect(
        "the driver of a negative fixture is not the launcher",
        test_launcher.launched(fixture) == fixture,
    )
    emulated = ["/usr/bin/qemu-aarch64-static", "-L", "/sysroot", *executable]
    expect(
        "a test of a cross build runs its emulator behind the launcher, and its program is the word after the emulator",
        test_launcher.launched([*launcher, "--emulator-words", "3", *emulated]) == emulated
        and test_launcher.launched_program([*launcher, "--emulator-words", "3", *emulated]) == executable[0],
    )
    expect(
        "the program of a test with no emulator is the word after the launcher, and of a command with no launcher its "
        "first word",
        test_launcher.launched_program([*launcher, "--build-dir", "/build", *executable]) == executable[0]
        and test_launcher.launched_program(executable) == executable[0],
    )
    expect(
        "a count of the emulator that leaves no program gives no program",
        test_launcher.launched_program([*launcher, "--emulator-words", str(len(emulated)), *emulated]) is None,
    )


def environment_unit_cases(expect: testing.Expect) -> None:
    """Check the clean environment that the launcher makes from its own environment (the environment)."""
    host = {
        "PATH": "/usr/bin::relative/bin:/bin:/usr/bin",
        "HOME": "/home/planted",
        "LD_LIBRARY_PATH": "/opt/lib:",
        "GIT_DIR": "/repo/.git",
        "LANG": "ru_RU.UTF-8",
        "TZ": "Europe/Moscow",
        "OPENBLAS_THREAD_TIMEOUT": "28",
        "OPENBLAS_NUM_THREADS": "1",
        "CRUCIBLE_PLANTED": "kept",
        "ASSAY_TEST_CXX": "/opt/g++",
        "SESSION_ORACLE_CACHE": "/cache",
        "ASAN_OPTIONS": "detect_leaks=0",
        test_launcher.LAUNCHED_ENV: "an_earlier_test",
        cost_meter.MAKEFLAGS_ENV: "-j4 --jobserver-auth=fifo:/tmp/planted.fifo",
        cost_meter.TEST_JOBSERVER_ENV: "-j4 --jobserver-auth=fifo:/tmp/earlier.fifo",
    }
    fixed = dict(test_launcher.canonical_environment(host))
    armed = test_launcher.ASAN_FIXED_OPTIONS
    expect(
        "the launcher keeps HOME, the sanitizer options and the variables of its prefixes",
        fixed["HOME"] == "/home/planted"
        and fixed["ASAN_OPTIONS"] == f"detect_leaks=0:{armed}"
        and fixed["CRUCIBLE_PLANTED"] == "kept"
        and fixed["ASSAY_TEST_CXX"] == "/opt/g++"
        and fixed["SESSION_ORACLE_CACHE"] == "/cache",
    )
    disarmed = dict(test_launcher.canonical_environment({**host, "ASAN_OPTIONS": "detect_invalid_pointer_pairs=0"}))
    expect(
        "the launcher arms the pointer pair checks of AddressSanitizer with no option in its environment, and after "
        "an option of its environment that turns them off, because the runtime takes the last value of an option",
        armed == "detect_invalid_pointer_pairs=2"
        and dict(test_launcher.canonical_environment({}))["ASAN_OPTIONS"] == armed
        and dict(test_launcher.canonical_environment({"ASAN_OPTIONS": ""}))["ASAN_OPTIONS"] == armed
        and disarmed["ASAN_OPTIONS"] == f"detect_invalid_pointer_pairs=0:{armed}",
    )
    expect(
        "the clean environment of a clean environment is the same environment, so a launcher in a test changes no "
        "option of the first one",
        test_launcher.canonical_environment(fixed) == test_launcher.canonical_environment(host)
        and test_launcher.asan_options(armed) == armed,
    )
    expect(
        "the launcher drops each other variable, the name of the test that it sets itself, and the two jobserver "
        "variables, so the clean environment holds no FIFO of a test run",
        not {
            "LD_LIBRARY_PATH",
            "GIT_DIR",
            test_launcher.LAUNCHED_ENV,
            cost_meter.MAKEFLAGS_ENV,
            cost_meter.TEST_JOBSERVER_ENV,
        }
        & set(fixed),
    )
    expect(
        "the launcher sets the locale and the time zone, also over the values of the shell",
        fixed["LANG"] == "C.UTF-8" and fixed["LC_ALL"] == "C.UTF-8" and fixed["TZ"] == "UTC",
    )
    expect(
        "the launcher sets a short spin of the threads of OpenBLAS, also over the value of the shell, and it sets no "
        "count of these threads",
        fixed["OPENBLAS_THREAD_TIMEOUT"] == "8" and not {"OPENBLAS_NUM_THREADS", "OMP_NUM_THREADS"} & set(fixed),
    )
    expect(
        "PATH keeps each absolute directory one time, and drops an empty item and a relative item",
        fixed["PATH"] == "/usr/bin:/bin",
    )
    expect(
        "a PATH with no absolute directory goes, and the result is sorted by name",
        "PATH" not in dict(test_launcher.canonical_environment({"PATH": ":relative"}))
        and list(test_launcher.canonical_environment(host)) == sorted(test_launcher.canonical_environment(host)),
    )
    expect(
        "a variable of FIXED_VALUES is not a kept variable, so a property cannot set it",
        not any(test_launcher.is_kept(name) for name, _ in test_launcher.FIXED_VALUES),
    )
    planted_root = {**host, cache_root.ROOT_VARIABLE: "/planted/caches"}
    rooted = dict(test_launcher.canonical_environment(planted_root))
    stopped = dict(test_launcher.canonical_environment({**host, cache_root.ROOT_VARIABLE: cache_root.OFF}))
    expect(
        "the launcher keeps the working directory and the script directory off sys.path, and it gives the "
        "directory pycache of the cache root of the environment to each Python process of the test",
        rooted[test_launcher.SAFE_PATH_ENV] == "1"
        and rooted[test_launcher.PYCACHE_PREFIX_ENV] == "/planted/caches/pycache"
        and test_launcher.NO_BYTECODE_ENV not in rooted,
    )
    with tempfile.TemporaryDirectory() as scratch:
        (Path(scratch) / test_launcher.TEST_GROUPS / "sample").mkdir(parents=True)
        master = [sys.executable, "-S", str(Path(scratch) / test_launcher.GUARD_MASTER)]
        derived = test_launcher.has_derived_inputs
        expect(
            "a rule test and a group test of the master guard get no trace, because loop test gives their inputs",
            derived([*master, "check", "--rule", "x"])
            and derived([*master, "witness", "--engine", "plugin"])
            and derived([*master, "selftest", "sample", "--part", "0/2"]),
        )
        doubled = [sys.executable, "-S", f"{scratch}/utils//bin/./guard"]
        expect(
            "a path of the master guard that is not in its normal form, as a CMake path that ends in '..' gives, also "
            "names the master guard",
            derived([*doubled, "witness", "--engine", "plugin"]) and derived([*doubled, "selftest", "sample"]),
        )
        expect(
            "the test of one module, a name that is no group, a different master and an empty command get the trace",
            not derived([*master, "selftest", "tests.loop.test_x"])
            and not derived([*master, "selftest", "core.cache"])
            and not derived([*master, "selftest", "absent"])
            and not derived([*master, "warnings", scratch])
            and not derived(
                [
                    sys.executable,
                    "-S",
                    str(Path(scratch) / test_launcher.MASTER),
                    "fixture",
                ]
            )
            and not derived(
                [
                    "/tree/build/bin/test_x",
                    str(Path(scratch) / test_launcher.GUARD_MASTER),
                ]
            )
            and not derived([]),
        )
    expect(
        "the clean environment holds no mark of a traced run, so a launcher in the test drops it",
        test_launcher.TRACED_ENV
        not in dict(test_launcher.canonical_environment({**host, test_launcher.TRACED_ENV: "1"})),
    )
    expect(
        "the clean environment holds no heap pad, so each round of the runner of repetitions keeps the key of a test",
        test_launcher.canonical_environment({**host, test_launcher.HEAP_PAD_ENV: "4080"})
        == test_launcher.canonical_environment(host),
    )
    expect(
        "with the caches off, the launcher stops the writes of compiled modules and names no prefix, as the masters do",
        stopped[test_launcher.NO_BYTECODE_ENV] == "1" and test_launcher.PYCACHE_PREFIX_ENV not in stopped,
    )


def level_unit_cases(expect: testing.Expect) -> None:
    """Check the need of a list of levels, the rows of the needs, the text of a skip and the key of the cache."""
    expect(
        "the need is the highest level of the list, an empty item adds nothing, and no level gives v1",
        x86level.parse_need("v1,v3,v2") == 3 and x86level.parse_need("v1,") == 1 and x86level.parse_need("") == 1,
    )
    for text in ("v0", "v5", "3", "v1,x"):
        try:
            x86level.parse_need(text)
            expect(f"the need {text!r} is refused", False)
        except x86level.LevelError:
            expect(f"the need {text!r} is refused", True)
    expect(
        "a host at or above the need gives no skip, and a host below it gives a text with the two levels",
        x86level.refusal(3, 3, "", "the test t") is None
        and x86level.refusal(4, 2, "v2", "the bench b")
        == "skip: the host runs the x86-64 level v2, which the request CRUCIBLE_ISA_LEVEL=v2 gives, and the bench b "
        "needs the level v4.  The program does not start",
    )
    with tempfile.TemporaryDirectory(prefix="x86level-") as scratch:
        build = Path(scratch)
        expect("a build with no file of needs has no need", x86level.needs_of(build) == {})
        (build / x86level.NEEDS_FILE).write_text("# a comment\nbench_a v4\n\ntest_b v3\n", encoding="utf-8")
        expect(
            "the file of needs gives the level of each row",
            x86level.needs_of(build) == {"bench_a": 4, "test_b": 3},
        )
        (build / x86level.NEEDS_FILE).write_text("bench_a 4\n", encoding="utf-8")
        try:
            x86level.needs_of(build)
            expect("a row with no level word is refused", False)
        except x86level.LevelError as problem:
            expect(
                "a row with no level word is refused, and the error names its line",
                ":1:" in str(problem),
            )
        (build / x86level.CACHE_FILE).write_text("an-earlier-boot - 4\n", encoding="ascii")
        try:
            x86level.host_level(build, "", "this-boot")
            expect("an entry of an earlier boot is not used", False)
        except x86level.LevelError as problem:
            expect(
                "an entry of an earlier boot is not used, so the check reads the probe, which this build has not",
                x86level.PROBE_LIBRARY in str(problem),
            )
        (build / x86level.CACHE_FILE).write_text("this-boot - 3\n", encoding="ascii")
        expect(
            "an entry of this boot and of the same request gives its level",
            x86level.host_level(build, "", "this-boot") == 3,
        )


def tmpdir_unit_cases(expect: testing.Expect) -> None:
    """Check that the option --tmpdir reads as one option with its value, before the command."""
    read = test_launcher.read_options(["--name", "t", "--tmpdir", "keep", "prog", "--tmpdir", "x"])
    expect(
        "--tmpdir keep reads as an option, and a word --tmpdir after the program is an argument of the test",
        read is not None and read[0].tmpdir == "keep" and read[1] == ["prog", "--tmpdir", "x"],
    )
    expect(
        "the program of a launched command with --tmpdir keep is the word after the option",
        test_launcher.launched(["python3", "-S", "/s/utils/bin/loop", "test-step", "--tmpdir", "keep", "/b/t"])
        == ["/b/t"],
    )


def needs_cases(expect: testing.Expect) -> None:
    """Check the needs that the configure of the build of the test wrote (the need of a test of TestLevel.cmake).

    The build gives each test the level of its flags, a test with a unit of x86-64-v4 the level v4, and a test with
    -mavx2 at least v3, because AVX2 is a feature of x86-64-v3.
    """
    build_text = os.environ.get(BUILD_VARIABLE, "")
    if not x86level.is_x86_64():
        expect("a host other than x86_64 writes no need", True)
        return
    if not build_text:
        expect(f"skip the needs of the build of the test: {NO_BUILD_REASON}", True)
        return
    build = Path(build_text)
    kind_file = build / cost_meter.KIND_FILE
    if not kind_file.is_file():
        expect(f"{BUILD_VARIABLE} names a configured build, with the file {cost_meter.KIND_FILE}", False)
        return
    needs = x86level.needs_of(build)
    kind = kind_file.read_text(encoding="ascii").strip()
    level_word = kind.rsplit("-", 1)[-1]
    level = x86level.LEVEL_WORDS.get(level_word, 1)
    expect(
        f"the test with a unit of x86-64-v4 needs v4, and the test with -mavx2 needs v3 or more, in the build {kind}",
        needs.get("test_target_units") == 4 and needs.get("test_swiss_table_avx2", 0) >= 3,
    )
    # test_types has no -m word of its own, and it links the libraries of the build.  So its need is the need of the
    # build, also in a build of -march=native with no level word (the floor of a program of TestLevel.cmake).  A build
    # at v1 writes no row of it.
    plain = needs.get("test_types", 1)
    expect(
        f"each target of the build of the level v{level} needs that level or more, and a plain test has a row of that "
        f"level",
        all(value >= level for value in needs.values()) and (level < 2 or plain == level),
    )
    lower = sorted(target for target, value in needs.items() if value < plain)
    expect(
        f"no target of the build {kind} needs less than the plain test test_types, v{plain}, so -mno-avx512f or a "
        f"lower -march of a target does not lower its need: {lower}",
        not lower,
    )


def ended_pid() -> int:
    """Return the PID of a child that ended and that its parent reaped, so no process holds it."""
    child = os.fork()
    if child == 0:
        os._exit(0)
    os.waitpid(child, 0)
    return child


def planted_group(cases: Callable[[Planted, testing.Expect], None]) -> testing.Group:
    """Return a group that runs one method of Planted with a fixture of its own in its own scratch directory.

    The groups can run at the same time (the groups at the same time of assay.core.testing).  Each one writes the
    planted registry and ledgers of its fixture.
    """

    def group(expect: testing.Expect) -> None:
        """Run the cases in a new scratch directory."""
        with tempfile.TemporaryDirectory(prefix="test-step-") as work:
            cases(Planted(Path(work)), expect)

    group.__name__ = cases.__name__
    return group


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each.  Each group of the launcher has a scratch directory of its own."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            planted_group(Planted.status_cases),
            planted_group(Planted.script_cases),
            planted_group(Planted.cpu_limit_cases),
            planted_group(Planted.limit_cases),
            planted_group(Planted.count_cases),
            planted_group(Planted.count_verdict_cases),
            planted_group(Planted.ledger_cases),
            planted_group(Planted.core_cases),
            planted_group(Planted.emulator_cases),
            planted_group(Planted.emulated_count_cases),
            planted_group(Planted.environment_cases),
            planted_group(Planted.scratch_cases),
            planted_group(Planted.reserved_cases),
            planted_group(Planted.host_profile_cases),
            planted_group(Planted.level_cases),
            level_unit_cases,
            tmpdir_unit_cases,
            needs_cases,
            fallen_row_cases,
            configured_row_cases,
            bench_scope_cases,
            version_unit_cases,
            launched_cases,
            environment_unit_cases,
        ),
    )
