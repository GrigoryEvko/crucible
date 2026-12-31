#!/usr/bin/env python3
"""Python gives each Vigil its configuration from the environment of the process, and the library reads none.

configuration_of of crucible_native.py builds the record CrucibleConfiguration
of vessel_api.h at each create.  The checks:

    record     the record has the version and the size of its layout, and the
               defaults with an empty environment: the reports FAILURES, the
               period 0 of each event, no directory, and tensors in the memory
               of PyTorch.  Only CRUCIBLE_TENSOR_MEMORY=1 gives the memory of
               Crucible
    reports    CRUCIBLE_PERF_VERBOSE that starts with 1 gives EACH_STEP, else
               CRUCIBLE_PERF_QUIET that starts with 1 gives NONE
    periods    a period is ASCII decimal digits of a number above zero that
               fits 64 bits, and each other value gives 0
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
    ConfigurationLayout,
    CrucibleConfiguration,
    PerfReports,
    TensorMemory,
    configuration_of,
    host_profiles_of,
    perf_reports_of,
    period_of,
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
    check(problems, record.tensor_memory == TensorMemory.OF_PYTORCH, "an empty environment keeps the memory of PyTorch")
    for value, wanted in (("1", TensorMemory.OF_CRUCIBLE), ("0", TensorMemory.OF_PYTORCH),
                          ("", TensorMemory.OF_PYTORCH), ("yes", TensorMemory.OF_PYTORCH)):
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


def check_periods(problems: list[str]) -> None:
    """A period is a decimal number above zero that fits 64 bits."""
    check(problems, period_of("12345") == 12345, "a decimal number gives its period")
    check(problems, period_of(str((1 << 64) - 1)) == (1 << 64) - 1, "the largest number of 64 bits is a period")
    for value in ("", "0", "-5", "+5", " 5", "5x", str(1 << 64), "\u0665"):
        check(problems, period_of(value) == 0, f"the value {value!r} gives the period of the event")
    check(problems, period_of(None) == 0, "an absent variable gives the period of the event")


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
    check_periods(problems)
    check_profiles(problems)
    for line in problems:
        print(f"  FAIL: {line}")
    if problems:
        return 1
    print("test_vessel_configuration: each check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
