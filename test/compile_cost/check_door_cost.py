"""Compile the probe of the frame door of a holder in each form, and fail when one call of the door costs too much.

usage: check_door_cost.py BUILD_DIR SOURCE_ROOT [--measure], or check_door_cost.py --selftest

Probe
    door_cost_with_mut.cpp of this directory gives four writers: a raw loop
    on a C array of 16 words, the frame door with_mut of a holder Keyed of a
    FixedArray<uint64_t, 16> with the same loop in its body, and the same two
    forms with a body that gives a small class (DOORS).  Each call of a door
    instantiates a body of its own and a ViewMut class of a fresh brand, so a
    cost of the door for each call is a cost of each unit that calls it.  The
    raw loop is the floor, and no door of an owner changes it.  The probe also
    gives a nest of four frames of holders (NESTS).

Nest
    A door instantiates its body one time for each call.  A candidate of the
    overload set of a door that has a scope brand of its own, and that tests
    the call of a body before an atom that refuses it, instantiates the body
    one more time.  In a nest of depth d the innermost body then instantiates
    2^d times.  So one call of a nest of NEST_DEPTH frames costs at most
    NEST_CEILINGS times NEST_DEPTH calls of one frame of its holder, in each
    kind.  A nest whose bodies instantiate two times each costs 1.5 to 2.2
    times its ceiling.

Compile
    The compile of the probe is the compile of REFERENCE_UNIT, the check of
    foundation/core/Scan.h, in the compile database of the build, with the
    probe as its source and the object in a temporary directory.  The compile
    is full: the door and the loop differ in the front end, in the code and in
    the debug information, and a parse alone counts only the first.

Count
    The count is the user instructions of the compiler and of each process
    that it starts, from a hardware counter (the instruction count of
    utils/assay/core/meter.py), as check_ceilings.py counts.  The cost of one
    call of a form is the count of the unit with CALLS instantiations of the
    form, minus the count of the unit with none, divided by CALLS.  The count
    of the headers then cancels.  A host with no exact counter, and a build
    with no REFERENCE_UNIT, give the exit SKIPPED.

Stable count
    The counter of a KVM guest can lose counts with no sign.  In the land
    run-005084, the compile with no instantiation counted 0.38 G less than
    its work, so each cost of one call rose by the same 0.012 G, and the
    check failed in the suite and passed alone.  So each count is the stable
    count of check_ceilings.py, through stable_count() of assay.core.meter
    (a lost count): the compile runs until two of its counts agree within
    COUNT_AGREEMENT or COUNT_AGREEMENT_FLOOR, and the count is the larger
    one.  A lost count then costs one more compile and no false verdict.
    Counts that do not agree in STABLE_COUNT_RUNS compiles give the exit
    SKIPPED.

Ceilings
    The kind of the build comes from the words of its compile (kind_of).
      asan       a word -fsanitize=address, as in the presets default and
                 bench-fuzz.  The sanitizer and the debug code make the loop
                 of a FixedArray cost many times the raw loop, and the door
                 costs at most CEILING_RATIO times that loop.  So one call of a
                 door costs at most CEILING_RATIO x ARRAY_LOOP_RATIO times one
                 call of its raw loop.  ARRAY_LOOP_RATIO is the measure of the
                 loop on the array against the raw loop on main df8fb4e97.  A
                 word that joins the address sanitizer with a second one, such
                 as -fsanitize=address,undefined, is no such word.
      tsan       a word -fsanitize=thread.  The loop costs about 0.011 G, and
                 each door that takes a closure costs more than 1.4 times
                 that, so the ceiling is the measure of one call of the door
                 with a margin of MARGIN (ABSOLUTE_CEILINGS).
      optimized  -O3 and no sanitizer with a runtime, as in the presets
                 release, release-v1 to release-v4, bench, verify and vessel:
                 an absolute ceiling, as for tsan, for each target level of
                 the last -march word.  Each such preset has trap flags: some
                 words -fsanitize= with the word TRAP_WORD.  They give no
                 runtime and no call, so they do not change the kind.  The
                 level changes the cost: x86-64 and x86-64-v2 cost about 14 %
                 more than native.  A level with no measure has no kind.
    A build of a different kind, such as ubsan-strict, aarch64 or a build
    with a profile or the analyzer (UNMEASURED_PREFIXES), compiles nothing
    and gives the exit SKIPPED.

--measure prints the cost of each form and judges no ceiling.  --selftest
compiles nothing.  It checks the kind of the words of each preset, and the
stable count on scripted counts.  Exit 0 when each door and each nest is at or
below its ceiling, 1 when one is above it or a compile fails, 2 on a usage
error, 77 for a skip.  Complexity: 1 + 2 x len(DOORS) + 2 x len(NESTS) stable
counts at most, each of two compiles, and of STABLE_COUNT_RUNS at most.  The
stable counts run at the same time.  The load of the host changes no count of
user instructions by more than the agreement of two counts.
"""

from __future__ import annotations

import json
import shlex
import sys
import tempfile
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# The unit of the compile database whose flags the probe gets (the compile).
REFERENCE_UNIT = "test/layer/checks/foundation/core/Scan.cpp"
PROBE_NAME = "door_cost_with_mut.cpp"
# The instantiations of a form in the counted unit (the count).
CALLS = 32
# Each door form and the raw loop form of its body (the probe).
DOORS = {"HolderWriter": "RawWriter", "HolderSummer": "RawSummer"}
# Each nest form and the form of one frame of its holder (the nest).
NESTS = {"HolderNest": "HolderWriter"}
# The frames of a nest (the nest).
NEST_DEPTH = 4
# The most that one call of a nest costs, as a multiple of NEST_DEPTH calls of one frame, for each kind of the
# ceilings (the nest).  Each optimized kind takes the ceiling of the key "optimized".  The measures on main
# 086cc0a99, with each body instantiated one time: asan 0.579, tsan 0.997, optimized x86-64-v3 0.960.  With the
# erasure twin of the frame door of a holder that tested the call first, so each body instantiated two times:
# asan 1.113, tsan 2.684, optimized x86-64-v3 2.517.  Each ceiling is its measure with a margin of 25 %.  The
# body gate of a reference capture (HoldsNoLinearValue of foundation/Linear.h) reads each reference member of the
# three bodies of the nest, and it raised the asan measure from 0.71 to 0.73 (tsan 1.08, optimized x86-64-v3
# 1.04).  The result gate scope_result_t of each frame door walks the result of each body, and it raised the
# asan measure by 0.009 more (0.711 to 0.720 on main 2c15702cc).  The owner decision of 2026-11-15 raises the
# asan ceiling to 0.80, which a nest with each body instantiated two times (1.113) still crosses.
NEST_CEILINGS = {"asan": 0.80, "tsan": 1.25, "optimized": 1.20}
# The most that one call of a door costs, as a multiple of one call of the loop on the array (the ceilings).  An
# emptied source of a moved unique view and the test of a large fixed run raised the doors in the asan kind to
# 1.112 and 1.118 times the loop.  The ceiling keeps a margin of 2 % over the higher one, by the owner decision of
# 2026-11-15 that a correct change raises its limit.
CEILING_RATIO = 1.14
# The loop on the FixedArray against the raw loop, in the asan kind, on main df8fb4e97: 0.0972 G against
# 0.0074 G for the writer, and 0.1132 G against 0.0230 G for the summer.  The body of a door of a holder runs the
# same loop on the same array.
ARRAY_LOOP_RATIO = {"HolderWriter": 13.14, "HolderSummer": 4.92}
# The margin of an absolute ceiling over its measure.
MARGIN = 1.10
# The measure of one call of each door, in G, with the store check of the body of a frame door
# (StoresNoBorrowOutside of foundation/core/CaptureStore.h), on main fae4f7ff7 with the commits of that check.
# An optimized build has one measure for each target level of its last -march word, because the level changes
# the cost: release, bench, verify and vessel (native), release-v4, release-v3, release-v2 and release-v1.  The
# doors of a holder are the measures on main be89a7c84, the higher one of two compiles where a run gave two.
# Each door calls its body through call_lent of foundation/Linear.h, which adds 11 to 15 % to one call.  The
# kinds native and x86-64-v3 are the measures with call_lent, the higher one of two compiles.  No gate
# builds x86-64-v4, x86-64-v2 or x86-64, so these levels take the rise of native for each door.  The kind tsan
# holds the highest measure of the tsan runs of the gate and of the preflights on main eb55772ac to 81337a95e:
# 0.0384 G for HolderWriter and 0.0439 G for HolderSummer.  The compile of one unit gives a count that differs
# by some percent from run to run, and one run in a loaded suite read 0.0409 G for HolderWriter.  The owner
# decision of 2026-11-15 lets a correct change raise its limit.
# HolderSummer has a higher measure at each optimized level.  The steps of a cursor stand in the loop, so GCC sees
# the known count of the elements and unrolls the loop.
MEASURED_CALLS = {
    "tsan": {"HolderWriter": 0.0384, "HolderSummer": 0.0439},
    "optimized native": {"HolderWriter": 0.0374, "HolderSummer": 0.0504},
    "optimized x86-64-v4": {"HolderWriter": 0.0374, "HolderSummer": 0.0505},
    "optimized x86-64-v3": {"HolderWriter": 0.0383, "HolderSummer": 0.0513},
    "optimized x86-64-v2": {"HolderWriter": 0.0419, "HolderSummer": 0.0544},
    "optimized x86-64": {"HolderWriter": 0.0418, "HolderSummer": 0.0545},
}
ABSOLUTE_CEILINGS = {kind: {door: MARGIN * value for door, value in doors.items()}
                     for kind, doors in MEASURED_CALLS.items()}
# The words of a compile whose cost no ceiling measured: the profile of the presets pgo-generate, pgo and
# pgo-release, and the analyzer of the preset analyzer.  Such a build has no kind (the ceilings).
UNMEASURED_PREFIXES = ("-fprofile-", "-fanalyzer", "-fauto-profile")
# The word that makes each sanitizer of a compile trap, with no runtime (the ceilings).
TRAP_WORD = "-fsanitize-trap=all"
# The words of a compile of each preset that decide its kind, and the kind (--selftest).
TRAPS = "-fsanitize=signed-integer-overflow -fsanitize=shift -fsanitize=integer-divide-by-zero " + TRAP_WORD
KIND_CASES = (
    ("default", "-O1 -fsanitize=address", "asan"),
    ("tsan", "-O1 -fsanitize=thread", "tsan"),
    ("ubsan-strict", "-O1 -fsanitize=undefined,float-cast-overflow", None),
    ("release", f"-O3 -march=native {TRAPS}", "optimized native"),
    ("release-v3", f"-O3 -march=native -march=x86-64-v3 {TRAPS}", "optimized x86-64-v3"),
    ("an optimized build with a runtime sanitizer", "-O3 -march=native -fsanitize=undefined", None),
    ("an optimized build with no sanitizer", "-O3 -march=native", "optimized native"),
    ("a level with no measure", f"-O3 -march=armv8.2-a {TRAPS}", None),
    ("a profile", f"-O3 -march=native -fprofile-use=/p {TRAPS}", None),
)
# The scripted counts of one stable count and its result (--selftest): the counts of the compiles in order, and the
# count that the stable count gives, None for a skip, or -1 for a compile that fails.  The lost count is the first
# compile of the land run-005084, 0.38 G under its work.
STABLE_CASES = (
    ("two counts that agree", (4_462_350_476, 4_462_055_696), 4_462_350_476),
    ("a lost count, then two that agree", (4_078_000_000, 4_462_350_476, 4_462_055_696), 4_462_350_476),
    ("a lost count after the first", (4_462_350_476, 4_078_000_000, 4_462_055_696), 4_462_350_476),
    ("counts that never agree", tuple(4_462_350_476 - step * 50_000_000 for step in range(6)), None),
    ("a host with no exact counter", (None,), None),
    ("a compile that fails", (-1,), -1),
)
GIGA = 1e9
# The exits of the check.
OK, FAILED, USAGE, SKIPPED = 0, 1, 2, 77
# The words that the compile of the probe drops, and the words whose next word it drops too.
DROPPED_WORDS = frozenset({"-c", "-MD", "-MMD"})
DROPPED_PAIRS = frozenset({"-o", "-MF", "-MT", "-MQ"})


def reference_command(build: Path) -> tuple[list[str], str, str] | None:
    """Return the words, the working directory and the source of the compile of REFERENCE_UNIT, or None."""
    database = build / "compile_commands.json"
    if not database.is_file():
        return None
    for entry in json.loads(database.read_text(encoding="utf-8")):
        if entry["file"].endswith(REFERENCE_UNIT):
            words = entry["arguments"] if "arguments" in entry else shlex.split(entry["command"])
            return list(words), entry["directory"], entry["file"]
    return None


def kind_of(words: list[str]) -> str | None:
    """Return the kind of the build of a compile (the ceilings), or None for a kind with no ceiling."""
    if any(word.startswith(UNMEASURED_PREFIXES) for word in words):
        return None
    if "-fsanitize=address" in words:
        return "asan"
    if "-fsanitize=thread" in words:
        return "tsan"
    has_sanitizer = any(word.startswith("-fsanitize=") for word in words)
    if "-O3" in words and (not has_sanitizer or TRAP_WORD in words):
        levels = [word.removeprefix("-march=") for word in words if word.startswith("-march=")]
        kind = f"optimized {levels[-1]}" if levels else None
        return kind if kind in MEASURED_CALLS else None
    return None


def probe_command(words: list[str], source: str, probe: Path, out: Path, form: str, calls: int) -> list[str]:
    """Return the compile of the probe with calls instantiations of form, and its object at out."""
    kept: list[str] = []
    skip_next = False
    for word in words:
        if skip_next:
            skip_next = False
            continue
        if word in DROPPED_PAIRS:
            skip_next = True
            continue
        if word in DROPPED_WORDS or word == source:
            continue
        kept.append(word)
    return [*kept, f"-DDOOR_COST_FORM={form}", f"-DDOOR_COST_COUNT={calls}", "-c", "-o", str(out), str(probe)]


def verdict(kind: str, door: str, per_call: dict[str, float]) -> bool:
    """Print the verdict of one door in a build of the kind, and return True when it is above its ceiling."""
    if kind == "asan":
        raw = DOORS[door]
        ceiling = CEILING_RATIO * ARRAY_LOOP_RATIO[door]
        ratio = per_call[door] / per_call[raw]
        is_over = ratio > ceiling
        print(f"check_door_cost: {door} is {ratio:.2f} x {raw}, ceiling {ceiling:.2f} x "
              f"({CEILING_RATIO:g} x the loop on the array){'  ABOVE THE CEILING' if is_over else ''}")
        return is_over
    ceiling = ABSOLUTE_CEILINGS[kind][door]
    is_over = per_call[door] > ceiling
    print(f"check_door_cost: {door} in the kind {kind}: ceiling {ceiling:.4f} G "
          f"({MARGIN:g} x {MEASURED_CALLS[kind][door]:.4f} G){'  ABOVE THE CEILING' if is_over else ''}")
    return is_over


def nest_verdict(kind: str, nest: str, per_call: dict[str, float]) -> bool:
    """Print the verdict of one nest in a build of the kind, and return True when it is above its ceiling."""
    single = NESTS[nest]
    ceiling = NEST_CEILINGS[kind.split()[0]]
    ratio = per_call[nest] / (NEST_DEPTH * per_call[single])
    is_over = ratio > ceiling
    print(f"check_door_cost: {nest} is {ratio:.2f} x {NEST_DEPTH} calls of {single}, ceiling {ceiling:.2f} "
          f"(the nest){'  ABOVE THE CEILING' if is_over else ''}")
    return is_over


def scripted_count(counts: tuple[int | None, ...]) -> Callable[[list[str], str], tuple[int | None, str]]:
    """Return a count of one compile that gives the counts in order, as counted_compile gives them (--selftest)."""
    remaining = list(counts)

    def count_of(_command: list[str], _directory: str) -> tuple[int | None, str]:
        """Give the next scripted count, with the error of a failed compile for -1."""
        count = remaining.pop(0)
        return count, "the scripted compile fails" if count == -1 else ""

    return count_of


def selftest() -> int:
    """Check the kind of the compile words of each preset (KIND_CASES) and the stable count (STABLE_CASES)."""
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "utils"))
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from check_ceilings import stable_count

    failures = 0
    for name, words, expected in KIND_CASES:
        found = kind_of(words.split())
        is_right = found == expected
        failures += int(not is_right)
        print(f"check_door_cost: {'ok  ' if is_right else 'FAIL'} the kind of {name} is {found}, expected {expected}")
    for name, counts, expected in STABLE_CASES:
        found, _ = stable_count([], "", scripted_count(counts))
        is_right = found == expected
        failures += int(not is_right)
        print(f"check_door_cost: {'ok  ' if is_right else 'FAIL'} the stable count of {name} is {found}, "
              f"expected {expected}")
    return FAILED if failures else OK


def main(argv: list[str]) -> int:
    """Compile the probe in each form, and judge the cost of each door (the ceilings)."""
    if argv == ["--selftest"]:
        return selftest()
    if len(argv) not in (2, 3) or (len(argv) == 3 and argv[2] != "--measure"):
        print(__doc__.splitlines()[2], file=sys.stderr)
        return USAGE
    build, root = Path(argv[0]).resolve(), Path(argv[1]).resolve()
    is_measure = len(argv) == 3
    sys.path.insert(0, str(root / "utils"))
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from check_ceilings import stable_count

    found = reference_command(build)
    if found is None:
        print(f"check_door_cost: the compile database of {build} has no {REFERENCE_UNIT}, so the check skips")
        return SKIPPED
    words, directory, source = found
    kind = kind_of(words)
    if kind is None and not is_measure:
        print("check_door_cost: the compile of this build has no kind with a ceiling, so the check skips (THE CEILINGS)")
        return SKIPPED
    probe = Path(__file__).resolve().parent / PROBE_NAME
    # A build of an absolute kind needs no raw loop.  --measure counts each form.
    forms = [form for door, raw in DOORS.items()
             for form in ((raw, door) if is_measure or kind == "asan" else (door,))]
    forms += [form for nest, single in NESTS.items() for form in (single, nest)]
    per_call: dict[str, float] = {}
    units = [(0, forms[0]), *((CALLS, form) for form in forms)]
    with tempfile.TemporaryDirectory() as scratch, ThreadPoolExecutor(max_workers=len(units)) as pool:
        outs = [Path(scratch) / f"probe-{number}.o" for number in range(len(units))]
        counts = pool.map(
            lambda out, unit: stable_count(probe_command(words, source, probe, out, unit[1], unit[0]), directory),
            outs, units)
        base, base_bytes = 0, 0
        for (calls, form), out, (count, error) in zip(units, outs, counts, strict=True):
            if count is None:
                reason = f"the counts of {form} with {calls} calls do not agree ({error})" if error else (
                    "the host gives no exact instruction counter")
                print(f"check_door_cost: {reason}, so the check skips")
                return SKIPPED
            if count < 0:
                print(f"check_door_cost: {PROBE_NAME} does not compile with {calls} calls of {form}: {error}")
                return FAILED
            if calls == 0:
                base, base_bytes = count, out.stat().st_size
                continue
            per_call[form] = (count - base) / CALLS / GIGA
            print(f"check_door_cost: one call of {form} {per_call[form]:.4f} G and "
                  f"{(out.stat().st_size - base_bytes) / CALLS:.0f} object bytes")
    if is_measure or kind is None:
        return OK
    failures = sum(int(verdict(kind, door, per_call)) for door in DOORS)
    failures += sum(int(nest_verdict(kind, nest, per_call)) for nest in NESTS)
    return FAILED if failures else OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
