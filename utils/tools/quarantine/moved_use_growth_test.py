"""Pin the cost of the walk of the kind moved-use to a growth linear in the calls on one object.

Usage: python3 moved_use_growth_test.py CXX PLUGIN

The kind moved-use of the rule view-escape (live.cpp, the moves) reads each call that takes an object by a
reference that writes it, and the registration block of the vessel gives one library to about 2500 calls of
distinct template instances.  The test writes two units of that shape into a temporary directory, with 1280 and
with 2560 such calls in one body.  It parses each unit with and with no PLUGIN, and it counts the user
instructions of each parse with assay.core.meter.  The plugin part of a parse is the count with the plugin minus
the count with no plugin.  A linear walk gives a ratio of the two plugin parts of about 2, a quadratic walk about
4, and a cubic walk about 8, so the test fails above a ratio of 3.  A host with no exact counter gives no count, and
the test then judges nothing and exits SKIP_EXIT.

The counter of a KVM guest can lose a part of a count with no sign (a lost count of assay.core.meter).  Each kept
gate run that ran the test, from run-005081 to run-005092, read plugin parts of 0.132 G and 0.263 G or 0.264 G, a
ratio of 1.99 to 2.00.  In
the land run-004989 the test read 0.132 G and 0.644 G, a ratio of 4.88: 0.644 G is 0.263 G and 0.381 G, so the parse
of 2560 calls with no plugin lost 0.381 G of its count, and the plugin part rose by that loss.  So each count of a
parse is the stable count of stable_count() of assay.core.meter, and a lost count costs one more parse and no false
verdict.  Counts that never agree give no count, and the test then judges nothing too.

Complexity: four stable counts of one generated unit each, each of two parses, and of STABLE_COUNT_RUNS of
assay.core.meter at most.
"""

from __future__ import annotations

import pathlib
import sys
import tempfile

_UTILS = pathlib.Path(__file__).resolve().parents[2]
if str(_UTILS) not in sys.path:
    sys.path.insert(0, str(_UTILS))

from assay.core import meter
from assay.core import registry as rule_registry

SMALL_CALLS = 1280
LARGE_CALLS = 2560
RATIO_LIMIT = 3.0
# The exit of a skip, which the property SKIP_RETURN_CODE of the test gives to ctest.
SKIP_EXIT = 77
PLUGIN_ARGUMENT = "-fplugin-arg-crucible_quarantine-"

HEAD = """\
// A registry whose move is no copy, given to many calls of distinct template
// instances in one body.
struct Registry {
    int count = 0;

    Registry() noexcept = default;
    Registry(Registry&& other) noexcept : count{other.count} { other.count = 0; }
    Registry& operator=(Registry&& other) noexcept {
        count = other.count;
        other.count = 0;
        return *this;
    }
    ~Registry() = default;
};

template <int Index>
[[gnu::noinline]] void register_one(Registry& registry) noexcept {
    registry.count += Index >= 0 ? 1 : 0;
}

void register_each(Registry& registry) noexcept {
"""

TAIL = """\
}

int count_after_each(Registry& registry) noexcept {
    register_each(registry);
    return registry.count;
}
"""


def unit_text(calls: int) -> str:
    """Give the text of a unit with CALLS calls of distinct instances on one registry."""
    body = "".join(f"    register_one<{index}>(registry);\n" for index in range(calls))
    return HEAD + body + TAIL


def padded_limit() -> str:
    """Give the limit of the row padded-list of utils/registry.txt, which the plugin needs.

    Raises:
        RuntimeError: If the registry gives the rule no limit
    """
    threshold = rule_registry.load().rules["padded-list"].threshold
    if threshold is None:
        raise RuntimeError("the row padded-list of utils/registry.txt has no limit")
    return f"{threshold.limit:g}"


def parse_count(cxx: str, unit: pathlib.Path, root: pathlib.Path, plugin: str | None) -> int | None:
    """Parse UNIT with -fsyntax-only, with PLUGIN or with no plugin, and give the stable count of its user instructions.

    Returns:
        The stable count of the parse, or None on a host with no exact counter and for counts that never agree

    Raises:
        RuntimeError: If a parse fails
    """
    command = [cxx, "-std=c++26", "-fsyntax-only", "-fdiagnostics-color=never"]
    if plugin is not None:
        arguments = {
            "root": root,
            "rules": root / "rules.txt",
            "mode": "report",
            "out": root / "reports",
            "padded-list-limit": padded_limit(),
        }
        command += [f"-fplugin={plugin}", *(f"{PLUGIN_ARGUMENT}{key}={value}" for key, value in arguments.items())]

    def count_once() -> int | None:
        """Parse the unit one time, and give its count, or None with no exact counter."""
        run = meter.measure([*command, str(unit)], count_instructions=True)
        if run.exit_code != 0:
            raise RuntimeError(
                f"the parse of {unit.name} {'with' if plugin else 'with no'} plugin ended with the exit {run.exit_code}"
            )
        return run.instructions

    count, counts = meter.stable_count(count_once)
    if count is None and counts:
        print(
            f"moved_use_growth_test: no two of {len(counts)} counts of the parse of {unit.name} "
            f"{'with' if plugin else 'with no'} plugin agree within {meter.COUNT_AGREEMENT:.1%}: {list(counts)}"
        )
    return count


def plugin_part(cxx: str, plugin: str, root: pathlib.Path, calls: int) -> int | None:
    """Give the user instructions of the plugin in the parse of a unit with CALLS calls, or None with no counter."""
    unit = root / "src" / f"calls_{calls}.cpp"
    unit.write_text(unit_text(calls), encoding="utf-8")
    with_plugin = parse_count(cxx, unit, root, plugin)
    with_no_plugin = parse_count(cxx, unit, root, None)
    if with_plugin is None or with_no_plugin is None:
        return None
    return with_plugin - with_no_plugin


def main() -> int:
    """Measure the two plugin parts and judge their ratio."""
    cxx, plugin = sys.argv[1], sys.argv[2]
    with tempfile.TemporaryDirectory(prefix="moved-use-growth-") as directory:
        root = pathlib.Path(directory)
        (root / "src").mkdir()
        (root / "reports").mkdir()
        rules = "# The rule table of the units of the test.\nquarantine src/\n"
        (root / "rules.txt").write_text(rules, encoding="utf-8")
        small = plugin_part(cxx, plugin, root, SMALL_CALLS)
        large = plugin_part(cxx, plugin, root, LARGE_CALLS)
    if small is None or large is None:
        print("moved_use_growth_test: the host gives no exact or no stable instruction count, so the test judges nothing")
        return SKIP_EXIT
    if small <= 0:
        print(
            f"moved_use_growth_test: the plugin part of {SMALL_CALLS} calls is {small} instructions, so no ratio "
            "stands.  The plugin did not read the unit"
        )
        return 1
    ratio = large / small
    print(
        f"moved_use_growth_test: plugin part {small / 1e9:.3f} G at {SMALL_CALLS} calls, {large / 1e9:.3f} G at "
        f"{LARGE_CALLS} calls, ratio {ratio:.2f}, limit {RATIO_LIMIT:g}"
    )
    if ratio > RATIO_LIMIT:
        print(
            "moved_use_growth_test: the walk of the kind moved-use grows faster than the calls on one object.  Keep "
            "each use and each effect to the head of its history (live.cpp, the moves)"
        )
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
