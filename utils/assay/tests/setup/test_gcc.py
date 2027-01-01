"""The test of the key of an install of assay.setup.gcc.

CI names its cache of the patched GCC with that key.  A key that stays equal after a change of the compiler gives an
old compiler, and a key that changes with a different tool builds the compiler again for nothing.

`guard selftest tests.setup.test_gcc` runs the test.
"""

import tempfile
from pathlib import Path

from assay.core import pins as pin_table
from assay.core import testing
from assay.setup import gcc

DIGEST = "ab" * 32
COMMIT = "0123456789" * 4


def planted_pins(
    commit: str = COMMIT, package_digest: str = DIGEST, tool_version: str = "1.0.0", text: str = "planted"
) -> tuple[pin_table.Pin, ...]:
    """Return a pin table with the compiler, one package of a cross target and one different tool."""
    return pin_table.parse(
        "# a planted pin table\nformat 1\n"
        f"pin gcc via=git version=16.2.1 source=https://example.invalid/gcc.git commit={commit} | {text}\n"
        f"pin binutils-bpf via=archive version=2.46 source=https://example.invalid/binutils.rpm "
        f"sha256={package_digest} | planted\n"
        f"pin gmp via=archive version={tool_version} source=https://example.invalid/gmp.tar.bz2 sha256={DIGEST} | tool\n",
        "planted",
    )


def key_cases(expect: testing.Expect) -> None:
    """Check which changes of the pins and of the patches change the key."""
    with tempfile.TemporaryDirectory(prefix="test-gcc-key-") as scratch:
        first = Path(scratch) / "0001-first.patch"
        second = Path(scratch) / "0002-second.patch"
        first.write_text("one\n", encoding="utf-8")
        second.write_text("two\n", encoding="utf-8")
        both = [first, second]
        key = gcc.install_key(planted_pins(), both)
        expect("the key is a digest of 64 digits", len(key) == 64 and pin_table.is_hex(key, 64))
        expect("the same inputs give the same key", gcc.install_key(planted_pins(), both) == key)
        expect(
            "a different tool does not change the key", gcc.install_key(planted_pins(tool_version="2.0.0"), both) == key
        )
        expect(
            "the text of a row does not change the key", gcc.install_key(planted_pins(text="new words"), both) == key
        )
        expect("a different commit changes the key", gcc.install_key(planted_pins(commit="9" * 40), both) != key)
        expect(
            "a different package of a cross target changes the key",
            gcc.install_key(planted_pins(package_digest="cd" * 32), both) != key,
        )
        expect("a patch less changes the key", gcc.install_key(planted_pins(), [first]) != key)
        second.write_text("three\n", encoding="utf-8")
        expect("a changed patch changes the key", gcc.install_key(planted_pins(), both) != key)


def refusal_cases(expect: testing.Expect) -> None:
    """Check that a table with no compiler gives no key."""
    table = tuple(pin for pin in planted_pins() if pin.name != gcc.PIN_NAME)
    try:
        gcc.install_key(table, [])
        is_refused = False
    except gcc.BuildError as error:
        is_refused = "no pin gcc" in str(error)
    expect("a table with no pin gcc is refused", is_refused)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (key_cases, refusal_cases))
