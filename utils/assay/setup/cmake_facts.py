"""The build of the pinned CMake: its patches, the words of its configure, the name of its directory, and its place in PATH.

`setup install cmake` builds the pinned source with these facts (the built tools of assay.setup.install).

Path of the programs
    The master guard calls prefer_pinned() at its start, and the master loop calls it for each subcommand that a person
    starts.  It puts the bin directory of the installed CMake first into PATH of that process.  Each child then takes
    the pinned cmake and the pinned ctest, such as the configure of the gate, a command of `loop heavy`, and a
    self-test.  Nothing outside of the process changes, and a host with no such install keeps its PATH.

The masters run at each call, so this module imports only hashlib and os, and it reads the one row of the pin itself.

`guard selftest tests.setup.test_install` does a test of the module.
"""

import hashlib
import os

UTILS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__))))
PINS = os.path.join(UTILS, "pins.txt")
# The patches of CMake, which the install applies in name sequence.  The head of each one gives its cause.
PATCHES = os.path.join(UTILS, "toolchain", "cmake", "patches")
PATCH_SUFFIX = ".patch"
# The start of the row of the pin, and the parts of the name of the directory of an install.
ROW = "pin cmake "
PREFIX = "cmake-"
SLUG = "build"
TAG_LENGTH = 16
# The words of the configure of CMake.  No command of the tree downloads through cmake or ctest, so the build needs no
# OpenSSL.  Its own curl takes libidn2 when the host has the development files, so one name of a directory would stand
# for two programs.
WORDS = (
    "-DCMAKE_BUILD_TYPE=Release",
    "-DCMAKE_USE_OPENSSL=OFF",
    "-DCMAKE_DISABLE_FIND_PACKAGE_Libidn2=ON",
    "-DBUILD_TESTING=OFF",
    "-DBUILD_CursesDialog=OFF",
    "-DBUILD_QtDialog=OFF",
)


def patches() -> list[str]:
    """Return the path of each patch of CMake, in name sequence."""
    return [os.path.join(PATCHES, name) for name in sorted(os.listdir(PATCHES)) if name.endswith(PATCH_SUFFIX)]


def identity() -> str:
    """Return the lines that name a build of CMake: each patch with its SHA-256, then the words of the configure.

    crucible_cmake_build_problem() of cmake/CMakePin.cmake reads the lines of the patches in the stamp.
    Complexity: linear in the size of the patches.
    """
    lines = []
    for path in patches():
        with open(path, "rb") as patch:
            lines.append(f"patch {os.path.basename(path)} {hashlib.sha256(patch.read()).hexdigest()}\n")
    return "".join([*lines, f"configure {' '.join(WORDS)}\n"])


def pinned_source() -> tuple[str, str]:
    """Return the version and the SHA-256 of the row of the pin cmake.

    Raises:
        OSError: If the pin table cannot be read
        ValueError: If the table has no row of cmake with the two fields
    """
    with open(PINS, encoding="utf-8") as table:
        row = next((line for line in table if line.startswith(ROW)), "")
    fields = dict(word.split("=", 1) for word in row.partition(" | ")[0].split()[2:] if "=" in word)
    if "version" not in fields or "sha256" not in fields:
        raise ValueError(f"{PINS} has no row of cmake with a version and a sha256")
    return fields["version"], fields["sha256"]


def pinned_directory(tools: str) -> str:
    """Return the directory of the pinned CMake in a tools directory, as directory_of() of assay.setup.install gives it.

    Raises:
        OSError: If the pin table or a patch cannot be read
        ValueError: If the table has no row of cmake
    """
    version, digest = pinned_source()
    tag = hashlib.sha256(f"{digest}\n{identity()}".encode()).hexdigest()[:TAG_LENGTH]
    return os.path.join(tools, f"{PREFIX}{version}-{SLUG}-{tag}")


def prefer_pinned() -> None:
    """Put the bin directory of the installed pinned CMake first into PATH of this process (the path of the programs).

    With no install at the pin, or with a pin table that does not read, PATH stays as it is.
    """
    cache = os.environ.get("XDG_CACHE_HOME") or os.path.join(os.path.expanduser("~"), ".cache")
    try:
        directory = os.path.join(pinned_directory(os.path.join(cache, "crucible", "tools")), "bin")
    except OSError, ValueError:
        return
    parts = os.environ.get("PATH", os.defpath).split(os.pathsep)
    if parts[0] != directory and os.path.isfile(os.path.join(directory, "cmake")):
        os.environ["PATH"] = os.pathsep.join([directory, *(part for part in parts if part != directory)])
