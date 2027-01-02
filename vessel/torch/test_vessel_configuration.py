#!/usr/bin/env python3
"""Python gives each Vigil its configuration from the environment of the process, and the library reads none.

configuration_of of crucible_native.py builds the record CrucibleConfiguration
of vessel_api.h at each create.  The checks:

    record     the record has the version and the size of its layout, and the
               defaults with an empty environment: the reports FAILURES, the
               memory helper AUTOMATIC, the period 0 of each event, no directory, and
               tensors in the memory of Crucible.  Only CRUCIBLE_TENSOR_MEMORY=0
               gives the memory of PyTorch
    reports    CRUCIBLE_PERF_VERBOSE that starts with 1 gives EACH_STEP, else
               CRUCIBLE_PERF_QUIET that starts with 1 gives NONE
    helper     CRUCIBLE_MEMORY_HELPER that starts with 0 gives OFF, one that
               starts with 1 gives ON, and each other value gives AUTOMATIC
    periods    a period is ASCII decimal digits of a number above zero that
               fits 64 bits, and each other value gives 0
    pauses     the longest pause of the recording is ASCII decimal digits of a
               number of milliseconds that fits 64 bits, and 0 permits no
               pause.  Each other value gives 10,000
    profiles   the directory of the host profiles is CRUCIBLE_HOST_PROFILE_DIR,
               else crucible/host-profiles under XDG_CACHE_HOME, else under
               HOME/.cache.  A relative value, a value with a ".." part and a
               value past 1024 characters count as absent, and a base loses
               its trailing slashes

Usage:
    python test_vessel_configuration.py

Exit 0 when each check passes, 1 otherwise.
"""

from __future__ import annotations

import ctypes
import sys
from pathlib import Path

# A caller starts this file by its path, so the vessel directory is not always
# on the import path.
sys.path.insert(0, str(Path(__file__).resolve().parent))

from crucible_native import (  # noqa: E402
    PRESET_RECORDING_PAUSE_MS,
    ConfigurationLayout,
    CrucibleConfiguration,
    CrucibleStatus,
    MemoryHelper,
    PerfReports,
    TensorMemory,
    configuration_of,
    host_profiles_of,
    memory_helper_of,
    perf_reports_of,
    period_of,
    recording_notes_of,
    recording_pause_ms_of,
)


def check(problems: list[str], is_held: bool, text: str) -> None:
    """Add text to problems when is_held is False."""
    if not is_held:
        problems.append(text)


def check_record(problems: list[str]) -> None:
    """The record of an empty environment holds its layout and the defaults."""
    record = configuration_of({})
    check(problems, record.version == ConfigurationLayout.VERSION, "the record holds the version of its layout")
    check(problems, record.size == ctypes.sizeof(CrucibleConfiguration), "the record holds its size")
    check(problems, record.pad0 == 0, "the pad word is zero")
    check(problems, record.memory_helper == MemoryHelper.AUTOMATIC,
          "an empty environment gives the memory helper AUTOMATIC")
    check(problems, record.tensor_memory == TensorMemory.OF_CRUCIBLE, "an empty environment gives the memory of Crucible")
    for value, wanted in (("1", TensorMemory.OF_CRUCIBLE), ("0", TensorMemory.OF_PYTORCH),
                          ("", TensorMemory.OF_CRUCIBLE), ("yes", TensorMemory.OF_CRUCIBLE)):
        given = configuration_of({"CRUCIBLE_TENSOR_MEMORY": value}).tensor_memory
        check(problems, given == wanted, f"CRUCIBLE_TENSOR_MEMORY={value!r} gives {wanted.name}")
    check(problems, record.perf_reports == PerfReports.FAILURES, "an empty environment gives the reports FAILURES")
    periods = (record.pmu_period_hardware, record.pmu_period_dynamic, record.pmu_period_software)
    check(problems, periods == (0, 0, 0), "an empty environment gives the period of each event")
    check(problems, record.host_profiles is None, "an empty environment names no directory of the host profiles")
    named = configuration_of({"CRUCIBLE_HOST_PROFILE_DIR": "/scratch/profiles",
                              "CRUCIBLE_PERF_PMU_PERIOD_IBS": "250000"})
    check(problems, named.host_profiles == b"/scratch/profiles", "the record holds the bytes of the directory")
    check(problems, named.pmu_period_dynamic == 250000, "the record holds the period of the dynamic events")


def check_reports(problems: list[str]) -> None:
    """The reports follow the two switches, and the verbose switch wins."""
    check(problems, perf_reports_of({"CRUCIBLE_PERF_QUIET": "1"}) == PerfReports.NONE, "QUIET=1 gives NONE")
    check(problems, perf_reports_of({"CRUCIBLE_PERF_QUIET": "10"}) == PerfReports.NONE,
          "a QUIET that starts with 1 gives NONE")
    check(problems, perf_reports_of({"CRUCIBLE_PERF_QUIET": "0"}) == PerfReports.FAILURES, "QUIET=0 gives FAILURES")
    check(problems, perf_reports_of({"CRUCIBLE_PERF_VERBOSE": "1"}) == PerfReports.EACH_STEP,
          "VERBOSE=1 gives EACH_STEP")
    check(problems, perf_reports_of({"CRUCIBLE_PERF_VERBOSE": "1", "CRUCIBLE_PERF_QUIET": "1"})
          == PerfReports.EACH_STEP, "VERBOSE=1 wins over QUIET=1")


def check_memory_helper(problems: list[str]) -> None:
    """0 turns the memory helper off, 1 turns it on, and with each other value the cores of the process decide."""
    for value, wanted in (("0", MemoryHelper.OFF), ("1", MemoryHelper.ON), ("", MemoryHelper.AUTOMATIC),
                          ("on", MemoryHelper.AUTOMATIC)):
        check(problems, memory_helper_of({"CRUCIBLE_MEMORY_HELPER": value}) == wanted,
              f"the value {value!r} gives {wanted.name}")
    check(problems, configuration_of({"CRUCIBLE_MEMORY_HELPER": "0"}).memory_helper == MemoryHelper.OFF,
          "the record holds the setting of the memory helper")


def check_periods(problems: list[str]) -> None:
    """A period is a decimal number above zero that fits 64 bits."""
    check(problems, period_of("12345") == 12345, "a decimal number gives its period")
    check(problems, period_of(str((1 << 64) - 1)) == (1 << 64) - 1, "the largest number of 64 bits is a period")
    for value in ("", "0", "-5", "+5", " 5", "5x", str(1 << 64), "\u0665"):
        check(problems, period_of(value) == 0, f"the value {value!r} gives the period of the event")
    check(problems, period_of(None) == 0, "an absent variable gives the period of the event")


def check_pauses(problems: list[str]) -> None:
    """The longest pause of the recording is a decimal number that fits 64 bits, and 0 is one."""
    check(problems, configuration_of({}).recording_pause_ms == PRESET_RECORDING_PAUSE_MS == 10_000,
          "an empty environment gives a longest pause of 10 seconds")
    check(problems, configuration_of({"CRUCIBLE_RECORDING_PAUSE_MS": "0"}).recording_pause_ms == 0,
          "the value 0 permits no pause")
    check(problems, recording_pause_ms_of("250") == 250, "a decimal number gives its pause")
    check(problems, recording_pause_ms_of(str((1 << 64) - 1)) == (1 << 64) - 1, "the largest number of 64 bits is a pause")
    for value in ("", "-5", "+5", " 5", "5ms", str(1 << 64), "\u0665"):
        check(problems, recording_pause_ms_of(value) == PRESET_RECORDING_PAUSE_MS, f"the value {value!r} gives the preset")


def check_notes(problems: list[str]) -> None:
    """The lines about the recording: none for a recording that the user does not feel, and one for each loss."""
    check(problems, not recording_notes_of(CrucibleStatus(), 1.0), "a recording with no pause and no loss has no line")
    short = CrucibleStatus(recording_pauses=1, recording_pause_ns=9_000_000)
    check(problems, not recording_notes_of(short, 1.0), "pauses of less than 1 % of the time have no line")
    paused = recording_notes_of(CrucibleStatus(recording_pauses=3, recording_pause_ns=310_000_000), 10.0)
    check(problems, paused == {"pauses": "The recording paused the program 3 times, 0.31 s in total. This ends when the "
                                         "replay starts. CRUCIBLE_RECORDING_PAUSE_MS=0 turns the pauses off."},
          f"the pauses of 3 % of the time give one line, and not {paused}")
    limited = recording_notes_of(CrucibleStatus(limited_pauses=1, longest_pause_ns=10_000_000_000), 100.0)
    check(problems, set(limited) == {"limit"} and "10.00 s" in limited["limit"], "a pause at its limit has a line")
    past = recording_notes_of(CrucibleStatus(iterations_past_log=2), 1.0)
    check(problems, set(past) == {"past log"}, "an iteration past the log has a line")
    foreign = recording_notes_of(CrucibleStatus(foreign_ops=12), 1.0)
    check(problems, set(foreign) == {"threads"} and "12 ops" in foreign["threads"], "ops of another thread have a line")


def check_profiles(problems: list[str]) -> None:
    """The directory of the host profiles follows its three variables in order."""
    check(problems, host_profiles_of({}) is None, "no variable names no directory")
    check(problems, host_profiles_of({"HOME": "/home/user/"}) == "/home/user/.cache/crucible/host-profiles",
          "HOME gives the directory under .cache, with no trailing slash of the base")
    check(problems, host_profiles_of({"HOME": "/home/user", "XDG_CACHE_HOME": "/var/cache/user"})
          == "/var/cache/user/crucible/host-profiles", "XDG_CACHE_HOME comes before HOME")
    check(problems, host_profiles_of({"XDG_CACHE_HOME": "/"}) == "/crucible/host-profiles",
          "the root as XDG_CACHE_HOME gives the directory under the root")
    check(problems, host_profiles_of({"XDG_CACHE_HOME": "cache", "HOME": "/home/user"})
          == "/home/user/.cache/crucible/host-profiles", "a relative XDG_CACHE_HOME counts as absent")
    named = {"CRUCIBLE_HOST_PROFILE_DIR": "/build/test-host-profiles/test_a/", "XDG_CACHE_HOME": "/var/cache/user"}
    check(problems, host_profiles_of(named) == "/build/test-host-profiles/test_a",
          "CRUCIBLE_HOST_PROFILE_DIR comes first, with no trailing slash")
    check(problems, host_profiles_of({"CRUCIBLE_HOST_PROFILE_DIR": "/"}) == "/", "the root stays the root")
    check(problems, host_profiles_of({"CRUCIBLE_HOST_PROFILE_DIR": "/tmp/../profiles"}) is None,
          "a value with a .. part counts as absent")
    check(problems, host_profiles_of({"HOME": "/" + "h" * 1024}) is None, "a value past 1024 characters counts as absent")


def main() -> int:
    """Run each check and report."""
    problems: list[str] = []
    check_record(problems)
    check_reports(problems)
    check_memory_helper(problems)
    check_periods(problems)
    check_pauses(problems)
    check_notes(problems)
    check_profiles(problems)
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_vessel_configuration: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
