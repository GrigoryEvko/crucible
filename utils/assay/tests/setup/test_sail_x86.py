"""The test of assay.setup.sail_x86: the pins, the prefix, the manifest and the place of an install of the model.

The test plants installs of some small files.  It downloads nothing and compiles nothing.  The probe of the module
steps an instruction with each new library, so a build of the library has its own check.

`guard selftest tests.setup.test_sail_x86` runs the test.
"""

import functools
import tempfile
from collections.abc import Callable
from pathlib import Path

from assay.core import pins as pin_table
from assay.core import testing
from assay.setup import sail_x86

DIGEST = "ab" * 32
OTHER_DIGEST = "cd" * 32
COMMIT = "0123456789" * 4


def planted_pins(sail_digest: str = DIGEST, via: str = "via=git") -> tuple[pin_table.Pin, ...]:
    """Return a pin table with a row for each of the three parts of the library."""
    model = f"commit={COMMIT}" if via == "via=git" else f"sha256={DIGEST}"
    return pin_table.parse(
        "# a planted pin table\nformat 1\n"
        f"pin gmp via=archive version=6.3.0 source=https://example.invalid/gmp.tar.bz2 sha256={DIGEST} | planted\n"
        f"pin sail via=archive version=0.20.3 platform=linux-x86_64 source=https://example.invalid/sail.tar.gz "
        f"sha256={sail_digest} | planted\n"
        f"pin sail-x86 {via} version=2026-12-19 source=https://example.invalid/sail-x86 {model} | planted\n",
        "planted",
    )


def refused(action: Callable[[], object], fragment: str) -> bool:
    """Return True when ACTION raises a ModelError with a message that holds FRAGMENT."""
    try:
        action()
    except sail_x86.ModelError as error:
        return fragment in str(error)
    return False


def plant_install(directory: Path, pins: sail_x86.Pins) -> Path:
    """Write an install of two files and its manifest."""
    (directory / "lib").mkdir(parents=True)
    (directory / "lib" / "libsail_x86.a").write_bytes(b"the model")
    (directory / "LICENSE").write_text("the license\n", encoding="utf-8")
    (directory / sail_x86.MANIFEST).write_text(sail_x86.manifest_text(directory, pins), encoding="utf-8")
    return directory


def pin_cases(expect: testing.Expect) -> None:
    """Check the pins of the tree and of planted tables."""
    tree = sail_x86.read_pins(pin_table.load())
    expect(
        "the tree pins the model by a commit, and Sail and GMP by a SHA-256",
        len(tree.model.commit) == 40 and len(tree.sail.digest) == 64 and len(tree.gmp.digest) == 64,
    )
    expect(
        "a table with no row of the model is refused",
        refused(
            lambda: sail_x86.read_pins(tuple(pin for pin in planted_pins() if pin.name != "sail-x86")),
            "no pin sail-x86",
        ),
    )
    expect(
        "a model that is no git source is refused",
        refused(lambda: sail_x86.read_pins(planted_pins(via="via=archive")), "via=git"),
    )


def prefix_cases(expect: testing.Expect) -> None:
    """Check the prefix that a build reads."""
    pins = sail_x86.read_pins(planted_pins())
    expect(
        "the default prefix holds the first digits of the commit",
        sail_x86.default_prefix(pins, {}) == Path.home() / ".local" / "sail-x86-0123456",
    )
    expect(
        "the variable names a different prefix",
        sail_x86.default_prefix(pins, {sail_x86.PREFIX_VARIABLE: "/opt/model"}) == Path("/opt/model"),
    )


def manifest_cases(expect: testing.Expect) -> None:
    """Check what verify() accepts and refuses."""
    with tempfile.TemporaryDirectory(prefix="setup-sail-x86-") as scratch:
        judge_manifests(expect, Path(scratch))


def judge_manifests(expect: testing.Expect, work: Path) -> None:
    """Plant installs below a directory, and check the verdict of verify() on each one."""
    pins = sail_x86.read_pins(planted_pins())
    good = plant_install(work / "good", pins)
    expect("an install that agrees with its manifest is accepted", not refused(lambda: sail_x86.verify(good, pins), ""))
    expect("an absent install is refused", refused(lambda: sail_x86.verify(work / "absent", pins), "holds no install"))
    other = sail_x86.read_pins(planted_pins(sail_digest=OTHER_DIGEST))
    expect("an install of another pin is refused", refused(lambda: sail_x86.verify(good, other), "sail "))
    changed = plant_install(work / "changed", pins)
    (changed / "lib" / "libsail_x86.a").write_bytes(b"another model")
    expect("a changed library is refused", refused(lambda: sail_x86.verify(changed, pins), "libsail_x86.a"))
    grown = plant_install(work / "grown", pins)
    (grown / "extra").write_text("extra\n", encoding="utf-8")
    expect("a file that the manifest does not name is refused", refused(lambda: sail_x86.verify(grown, pins), "extra"))
    short = plant_install(work / "short", pins)
    (short / "LICENSE").unlink()
    expect("an install with no license is refused", refused(lambda: sail_x86.verify(short, pins), "LICENSE"))


def place_cases(expect: testing.Expect) -> None:
    """Check where an install can go, and that the new install takes the place of the old one."""
    with tempfile.TemporaryDirectory(prefix="setup-sail-x86-") as scratch:
        judge_places(expect, Path(scratch))


def judge_places(expect: testing.Expect, work: Path) -> None:
    """Plant prefixes below a directory, and check the verdict of check_target() and the move of publish()."""
    pins = sail_x86.read_pins(planted_pins())
    foreign = work / "foreign"
    foreign.mkdir()
    (foreign / "notes").write_text("notes\n", encoding="utf-8")
    expect("a directory with other files is refused", refused(lambda: sail_x86.check_target(foreign), "not an install"))
    empty = work / "empty"
    empty.mkdir()
    old = plant_install(work / "place", pins)
    accepted = [functools.partial(sail_x86.check_target, target) for target in (work / "absent", empty, old)]
    expect("an absent, an empty and an old prefix are accepted", not any(refused(check, "") for check in accepted))
    (old / "old").write_text("old\n", encoding="utf-8")
    sail_x86.publish(plant_install(work / "staging", pins), old)
    expect(
        "the new install takes the place of the old one, and no other directory stays",
        not (old / "old").exists()
        and not refused(lambda: sail_x86.verify(old, pins), "")
        and not (work / "staging").exists()
        and not list(work.glob(".place.*")),
    )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (pin_cases, prefix_cases, manifest_cases, place_cases))
