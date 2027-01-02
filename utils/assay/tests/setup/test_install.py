"""The test of the install of the pinned tools (assay.setup.install): the directories, the checks and the install.

Each check of a property also runs against a stand-in for the behavior that
the property forbids, and the check must reject that stand-in.  An install of
a planted tool runs with no network: a planted pin table names the SHA-256 of
a planted archive, and the fetch copies the archive.

`guard selftest tests.setup.test_install` runs the test.  Each case prints one
line.  Exit 0 when each case holds, else 1.
"""

import os
import shutil
import stat
import sys
import tarfile
import tempfile
import time
import zipfile
from collections.abc import Callable, Iterator
from contextlib import contextmanager
from dataclasses import replace
from pathlib import Path
from typing import Literal
from unittest import mock

from assay.core import cache, git
from assay.core import pins as pin_table
from assay.core.paths import GUARD, LOOP
from assay.setup import cmake_facts, install

KNOWN_ABC = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
DAY = 86400.0
type Expect = Callable[[str, bool], None]


def refused(action: Callable[[], object], status: int | None = None) -> bool:
    """Whether an action raises an InstallError, with the status when one is given."""
    try:
        action()
    except install.InstallError as error:
        return status is None or error.status == status
    return False


@contextmanager
def environment(**values: str | None) -> Iterator[None]:
    """Set (a string) or remove (None) environment variables for the block."""
    saved = {name: os.environ.get(name) for name in values}
    try:
        for name, value in values.items():
            if value is None:
                os.environ.pop(name, None)
            else:
                os.environ[name] = value
        yield
    finally:
        for name, value in saved.items():
            if value is None:
                os.environ.pop(name, None)
            else:
                os.environ[name] = value


def set_age(path: Path, days: float) -> None:
    """Make a file when it is absent, and set its modification time to a number of days ago."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.touch()
    moment = time.time() - days * DAY
    os.utime(path, (moment, moment))


# ── The directories ────────────────────────────────────────────────


def replacing_publish(staging: Path, final: Path) -> bool:
    """A stand-in for a publish that replaces the directory at the final path."""
    shutil.rmtree(final, ignore_errors=True)
    staging.rename(final)
    return True


def publish_keeps_tool(publish: Callable[[Path, Path], bool], root: Path) -> bool:
    """Publish onto a path that holds a tool.  True when the tool stays, and the publish reports the refusal."""
    (root / "staged").mkdir(parents=True)
    (root / "taken").mkdir()
    (root / "staged" / "file").write_text("new\n", encoding="utf-8")
    (root / "taken" / "file").write_text("old\n", encoding="utf-8")
    return not publish(root / "staged", root / "taken") and (root / "taken" / "file").read_text() == "old\n"


def prune_every_other(root: Path, prefix: str, keep: Path, now: float | None = None) -> list[Path]:
    """A stand-in for a prune that removes each other directory of the tool."""
    removed = [child for child in root.iterdir() if child.name.startswith(prefix) and child != keep]
    for child in removed:
        shutil.rmtree(child)
    return removed


def prune_keeps_recent(prune: Callable[..., list[Path]], root: Path) -> bool:
    """True when a prune removes the tool of 15 days and the staging directory of 2 days, and keeps the tool of 13
    days, the pinned tool, a tool of another prefix and the staging directory of today."""
    for name in ("kit-old", "kit-recent", "kit-pinned", "other-old", ".staging.old", ".staging.new"):
        (root / name).mkdir(parents=True)
    set_age(root / "kit-old" / install.LAST_USE, 15)
    set_age(root / "kit-recent" / install.LAST_USE, 13)
    set_age(root / "kit-pinned" / install.LAST_USE, 30)
    set_age(root / "other-old" / install.LAST_USE, 30)
    set_age(root / ".staging.old", 2)
    prune(root, "kit-", root / "kit-pinned")
    return (not (root / "kit-old").exists() and (root / "kit-recent").is_dir() and (root / "kit-pinned").is_dir()
            and (root / "other-old").is_dir() and not (root / ".staging.old").exists()
            and (root / ".staging.new").is_dir())


def directory_cases(expect: Expect, work: Path) -> None:
    """Check the tools directory, the publish, the prune and the record of a use."""
    with environment(XDG_CACHE_HOME=str(work / "xdg"), HOME=str(work / "home"), CRUCIBLE_CACHE_DIR=None):
        expect("the tools directory follows XDG_CACHE_HOME", cache.tools_root() == work / "xdg" / "crucible" / "tools")
    with environment(XDG_CACHE_HOME=None, HOME=str(work / "home"), CRUCIBLE_CACHE_DIR=None):
        expect("the tools directory falls back to the .cache directory of HOME",
               cache.tools_root() == work / "home" / ".cache" / "crucible" / "tools")
        expect("the check of the directory rejects another directory",
               cache.tools_root() != work / "elsewhere" / ".cache" / "crucible" / "tools")
    with environment(XDG_CACHE_HOME=None, HOME=str(work / "home"), CRUCIBLE_CACHE_DIR=str(work / "scratch")):
        expect("a scratch CRUCIBLE_CACHE_DIR does not move the tools directory",
               cache.tools_root() == work / "home" / ".cache" / "crucible" / "tools")
    with environment(XDG_CACHE_HOME=None, HOME=str(work / "home"), CRUCIBLE_CACHE_DIR="off"):
        expect("CRUCIBLE_CACHE_DIR=off does not hide the tools directory",
               cache.tools_root() == work / "home" / ".cache" / "crucible" / "tools")
    expect("the digest tag is the first 16 digits", install.digest_tag("0123456789abcdef0123") == "0123456789abcdef")
    free = work / "free"
    (free / "staged").mkdir(parents=True)
    (free / "staged" / "file").write_text("new\n", encoding="utf-8")
    expect("a publish moves a staged tool to a free path",
           install.publish(free / "staged", free / "final") and (free / "final" / "file").read_text() == "new\n"
           and not (free / "staged").exists())
    expect("a publish keeps a tool that another install placed", publish_keeps_tool(install.publish, work / "taken"))
    expect("the check of the publish rejects a publish that replaces the tool",
           not publish_keeps_tool(replacing_publish, work / "replaced"))
    expect("a prune removes only what no run used", prune_keeps_recent(install.prune, work / "prune"))
    expect("the check of the prune rejects a prune of each other tool",
           not prune_keeps_recent(prune_every_other, work / "prune-all"))
    set_age(work / "mark" / "stale" / install.LAST_USE, 2 / 24)
    set_age(work / "mark" / "fresh" / install.LAST_USE, 0.5 / 24)
    fresh_before = (work / "mark" / "fresh" / install.LAST_USE).stat().st_mtime
    install.mark_used(work / "mark" / "stale")
    install.mark_used(work / "mark" / "fresh")
    expect("a use touches a stale marker and keeps a fresh one",
           time.time() - (work / "mark" / "stale" / install.LAST_USE).stat().st_mtime < 300
           and (work / "mark" / "fresh" / install.LAST_USE).stat().st_mtime == fresh_before)


# ── The checks of the tools ────────────────────────────────────────


def write_manifest(directory: Path, lineage: dict[str, str], grammar: str) -> Path:
    """Write a MANIFEST.txt with the lineage, and the grammar commit in place of the pinned one."""
    directory.mkdir(parents=True, exist_ok=True)
    fields = {"kit": "synthetic", **lineage, "grammar_commit": grammar}
    (directory / "MANIFEST.txt").write_text("".join(f"{key:<19}{value}\n" for key, value in fields.items()),
                                            encoding="utf-8")
    return directory


def write_stand_in(directory: Path, version: str, stamp: str) -> Path:
    """Write a stand-in cmake install whose cmake and ctest give VERSION, with a stamp, or none when it is empty."""
    (directory / "bin").mkdir(parents=True)
    for name in ("cmake", "ctest"):
        program = directory / "bin" / name
        program.write_text(f'#!/bin/sh\necho "{name} version {version}"\necho\n'
                           f'echo "CMake suite maintained and supported by Kitware."\n', encoding="utf-8")
        program.chmod(0o755)
    if stamp:
        (directory / install.STAMP).write_text(stamp, encoding="utf-8")
    return directory


def check_cases(expect: Expect, work: Path) -> None:
    """Check the SHA-256, the lineage, the fork parse, the version checks, the platforms and the stamps."""
    table = pin_table.load()
    (work / "abc").write_bytes(b"abc")
    expect("sha256_of computes the known digest of 'abc'", install.sha256_of(work / "abc") == KNOWN_ABC)
    expect("the comparison of a digest rejects a wrong digest", install.sha256_of(work / "abc") != "deadbeef")
    lineage = install.kit_lineage(table)
    expect("verify_lineage accepts the pinned lineage",
           not refused(lambda: install.verify_lineage(write_manifest(work / "good", lineage,
                                                                     lineage["grammar_commit"]), lineage)))
    expect("verify_lineage rejects a wrong grammar commit",
           refused(lambda: install.verify_lineage(write_manifest(work / "wrong", lineage, "0" * 40), lineage), 2))
    (work / "empty").mkdir()
    expect("verify_lineage rejects a kit with no MANIFEST", refused(lambda: install.verify_lineage(work / "empty",
                                                                                                 lineage), 2))
    expect("the parse check accepts the conditional in the argument list",
           not refused(lambda: install.check_fork_parse("(argument_list (preproc_ifdef (preproc_else)))")))
    expect("the parse check rejects an ERROR node",
           refused(lambda: install.check_fork_parse("(argument_list (preproc_ifdef) (ERROR))"), 2))
    expect("the parse check rejects an output with no conditional",
           refused(lambda: install.check_fork_parse("(argument_list (number_literal))"), 2))
    ruff_pin = install.pin_of(install.TOOLS["ruff"], table, "linux-x86_64")
    expect("the version check of ruff accepts the pinned version",
           not refused(lambda: install.check_named_version("ruff", f"ruff {ruff_pin.version}", ruff_pin.version)))
    expect("the version check of ruff rejects another version",
           refused(lambda: install.check_named_version("ruff", "ruff 0.1.0", ruff_pin.version), 2))
    expect("the version check rejects the line of a different program",
           refused(lambda: install.check_named_version("ruff", f"mypy {ruff_pin.version}", ruff_pin.version), 2))
    cmake = install.TOOLS["cmake"]
    cmake_pin = install.pin_of(cmake, table, "linux-x86_64")
    version = cmake_pin.version
    expect("the version check of cmake accepts the pinned version",
           not refused(lambda: install.check_version_line("cmake", f"cmake version {version}", version)))
    expect("the version check of cmake rejects a different version",
           refused(lambda: install.check_version_line("ctest", "ctest version 4.3.0", version), 2))
    expect("the version check of cmake rejects a version with a suffix",
           refused(lambda: install.check_version_line("cmake", f"cmake version {version}-rc1", version), 2))
    expect("the version check of cmake rejects the line of the other program",
           refused(lambda: install.check_version_line("ctest", f"cmake version {version}", version), 2))
    formatter_pin = install.pin_of(install.TOOLS["clang-format"], table, "linux-x86_64")
    expect("the version check of clang-format accepts the line of the wheel, and rejects the line of a host build",
           not refused(lambda: install.check_version_line("clang-format", f"clang-format version "
                                                          f"{formatter_pin.version}", formatter_pin.version))
           and refused(lambda: install.check_version_line("clang-format", f"clang-format version "
                                                          f"{formatter_pin.version} (Fedora 22.1.8-4.fc44)",
                                                          formatter_pin.version), 2))
    mold_pin = install.pin_of(install.TOOLS["mold"], table, "linux-x86_64")
    mold_line = f"mold {mold_pin.version} (8de38c35a2df16a25f7ff87ac3ad07156a925beb; compatible with GNU ld)"
    expect("the version check of mold accepts the line of the release, and rejects another version and another program",
           not refused(lambda: install.check_mold_version(mold_line, mold_pin.version))
           and refused(lambda: install.check_mold_version(mold_line.replace(mold_pin.version, "2.40.4"),
                                                          mold_pin.version), 2)
           and refused(lambda: install.check_mold_version(f"GNU ld (GNU Binutils) {mold_pin.version}",
                                                          mold_pin.version), 2))
    expect("each tool resolves linux-x86_64 with a row of that platform or a source row of each host, and the kit "
           "and clang-format resolve darwin-aarch64",
           all(install.pin_of(install.TOOLS[name], table, "linux-x86_64").platform in ("linux-x86_64", "")
               for name in install.TOOLS)
           and all(install.pin_of(tool, table, "linux-x86_64").platform == "linux-x86_64"
                   for tool in install.TOOLS.values() if "" not in tool.slugs)
           and all(install.pin_of(install.TOOLS[name], table, "darwin-aarch64").platform == "darwin-aarch64"
                   for name in ("tree-sitter", "clang-format")))
    expect("a platform with no pin is rejected with the status 4",
           refused(lambda: install.pin_of(install.TOOLS["tree-sitter"], table, "windows-i686"), 4)
           and refused(lambda: install.pin_of(install.TOOLS["mold"], table, "darwin-aarch64"), 4))
    expect("the pin of cmake is the release source of its version, which serves each host",
           cmake_pin.platform == ""
           and cmake_pin.source.endswith(f"/Kitware/CMake/releases/download/v{version}/cmake-{version}.tar.gz"))
    root = work / "tools"
    for name, slug in (("tree-sitter", "linux-x64"), ("mold", "x86_64"), ("clang-format", "x86_64")):
        tool = install.TOOLS[name]
        pin = install.pin_of(tool, table, "linux-x86_64")
        directory = install.directory_of(tool, pin, root, table)
        expect(f"the directory of {name} is in the tools directory, and its name holds the version, the platform "
               f"and the digest tag",
               directory.parent == root and directory.name == f"{tool.prefix}{pin.version}-{slug}-{pin.digest[:16]}")
    stand = work / "stand"
    stamp = install.cmake_stamp(cmake_pin, "build", table)
    unpatched = "".join(line for line in stamp.splitlines(keepends=True) if not line.startswith("patch "))
    good = write_stand_in(stand / "pinned", version, stamp)
    expect("verify_installed accepts an install at the pin",
           not refused(lambda: install.verify_installed(cmake, good, cmake_pin, table)))
    cases = {
        "programs of another version": write_stand_in(stand / "other", "4.3.0", stamp),
        "an install with no stamp": write_stand_in(stand / "unstamped", version, ""),
        "the stamp of another pin": write_stand_in(stand / "stale", version, stamp.replace(version, "4.3.0", 1)),
        "the stamp of a build with no patch": write_stand_in(stand / "unpatched", version, unpatched),
    }
    for what, directory in cases.items():
        expect(f"verify_installed rejects {what}",
               refused(lambda: install.verify_installed(cmake, directory, cmake_pin, table), 2))
    expect("verify_installed rejects an absent install with the status 3",
           refused(lambda: install.verify_installed(cmake, stand / "absent", cmake_pin, table), 3))
    (good / "bin" / "ctest").unlink()
    expect("verify_installed rejects an install with no ctest",
           refused(lambda: install.verify_installed(cmake, good, cmake_pin, table), 2))


# ── An install with no network ─────────────────────────────────────


def planted_table(source: Path, digest: str, name: str, via: str = "archive", version: str = "9.9.9") -> install.Pins:
    """Return a pin table with one pin of the tool NAME for this host, with the source and the digest."""
    return pin_table.parse(f"# a planted pin table\nformat 1\npin {name} via={via} version={version} "
                           f"platform={pin_table.host_platform()} source=file://{source} sha256={digest} | a stand-in\n",
                           "planted")


def copy_fetch(url: str, target: Path) -> None:
    """A fetch with no network: copy the file of a file URL."""
    shutil.copyfile(url.removeprefix("file://"), target)


def leftovers(root: Path) -> list[str]:
    """Return the staging and retired directories that an install left in the tools directory."""
    return sorted(child.name for child in root.iterdir() if child.name.startswith((install.STAGING_PREFIX,
                                                                                  install.RETIRED_PREFIX)))


# ── A program of a wheel with no network ───────────────────────────


def planted_formatter_wheel(path: Path, version: str, package: str = "clang_format") -> Path:
    """Write the wheel of a stand-in clang-format, and return its path.

    The program is in the directory PACKAGE/data/bin, and it gives VERSION.
    The zip keeps no mode bits, as the wheel of PyPI.
    """
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr(f"{package}/data/bin/clang-format", f'#!/bin/sh\necho "clang-format version {version}"\n')
    return path


def planted_formatter_table(source: Path) -> install.Pins:
    """Return a pin table with one clang-format of this host, with the source and its SHA-256."""
    return planted_table(source, install.sha256_of(source), "clang-format")


def wheel_cases(expect: Expect, work: Path) -> None:
    """Install a planted wheel of clang-format, and refuse a program of a different version and a wheel with none."""
    if pin_table.host_platform() not in install.TOOLS["clang-format"].slugs:
        expect("the install cases of a wheel need a host platform of clang-format", True)
        return
    good = planted_formatter_wheel(work / "good.whl", "9.9.9")
    table = planted_formatter_table(good)
    root = work / "install"
    directory = install.install("clang-format", root, copy_fetch, table)
    expect(
        "an install of a planted wheel gives its program the mode bit, checks it and stamps it",
        install.is_executable(directory / "bin" / "clang-format")
        and (directory / install.STAMP).read_text() == f"9.9.9 {install.sha256_of(good)}\n"
        and leftovers(root) == [],
    )
    expect(
        "--print-bin prints the installed program",
        install.program("clang-format", root, table) == directory / "bin" / "clang-format",
    )
    other = planted_formatter_wheel(work / "other.whl", "9.9.8")
    other_root = work / "other-version"
    expect(
        "an install refuses a program that gives a different version, with the status 2, and adds nothing",
        refused(lambda: install.install("clang-format", other_root, copy_fetch, planted_formatter_table(other)), 2)
        and sorted(child.name for child in other_root.iterdir()) == [],
    )
    empty = planted_formatter_wheel(work / "empty.whl", "9.9.9", "other_package")
    empty_root = work / "no-program"
    expect(
        "an install refuses a wheel with no directory clang_format/data/bin, with the status 2, and adds nothing",
        refused(lambda: install.install("clang-format", empty_root, copy_fetch, planted_formatter_table(empty)), 2)
        and sorted(child.name for child in empty_root.iterdir()) == [],
    )


# ── A tarball of mold with no network ──────────────────────────────


def planted_mold_tarball(directory: Path, version: str, has_link: bool = True) -> Path:
    """Write the tarball of a stand-in mold with programs that give VERSION, and return its path.

    The tarball has the layout of a release of mold: the top directory
    mold-9.9.9-x86_64-linux holds bin/mold and, with has_link, the link
    bin/ld.mold to it.
    """
    top ="mold-9.9.9-x86_64-linux"
    tree = directory / "tree"
    (tree / top / "bin").mkdir(parents=True)
    program = tree / top / "bin" / "mold"
    program.write_text(f'#!/bin/sh\necho "mold {version} (0000000; compatible with GNU ld)"\n', encoding="utf-8")
    program.chmod(0o755)
    if has_link:
        (tree / top / "bin" / "ld.mold").symlink_to("mold")
    path = directory / f"{top}.tar.gz"
    with tarfile.open(path, "w:gz") as archive:
        archive.add(tree / top, arcname=top)
    return path


def planted_mold_table(source: Path) -> install.Pins:
    """Return a pin table with one mold of this host, with the source and its SHA-256."""
    return planted_table(source, install.sha256_of(source), "mold")


def tarball_cases(expect: Expect, work: Path) -> None:
    """Install a planted tarball of mold and find it again.

    Then refuse a download with a different digest, a tarball with no
    ld.mold, a mold of a different version and a mold that is missing.
    """
    if pin_table.host_platform() not in install.TOOLS["mold"].slugs:
        expect("the install cases of mold need a host platform of mold", True)
        return
    good = planted_mold_tarball(work / "good", "9.9.9")
    table = planted_mold_table(good)
    root = work / "install"
    directory = install.install("mold", root, copy_fetch, table)
    expect(
        "an install of a planted tarball unpacks mold and its link ld.mold, checks them and stamps them",
        install.is_executable(directory / "bin" / "ld.mold")
        and (directory / install.STAMP).read_text() == f"9.9.9 {install.sha256_of(good)}\n"
        and leftovers(root) == [],
    )
    expect("--print-bin prints the bin directory that holds ld.mold",
           install.program("mold", root, table) == directory / "bin")
    expect("the installed tool is found, and a second install keeps it",
           install.installed("mold", root, table) == directory
           and install.install("mold", root, copy_fetch, table) == directory)
    wrong_root = work / "wrong-digest"
    expect(
        "an install refuses a download whose SHA-256 is not the digest of its pin, with the status 2, and installs "
        "nothing and leaves no staging directory",
        refused(lambda: install.install("mold", wrong_root, copy_fetch, planted_table(good, "0" * 64, "mold")), 2)
        and sorted(child.name for child in wrong_root.iterdir()) == [],
    )
    expect("a tool that is absent is not installed, with the status 3",
           refused(lambda: install.installed("mold", work / "nothing", table), 3))
    unlinked =planted_mold_tarball(work / "unlinked", "9.9.9", has_link=False)
    unlinked_root = work / "no-link"
    expect(
        "an install refuses a tarball with no ld.mold, with the status 2, and adds nothing",
        refused(lambda: install.install("mold", unlinked_root, copy_fetch, planted_mold_table(unlinked)), 2)
        and sorted(child.name for child in unlinked_root.iterdir()) == [],
    )
    other = planted_mold_tarball(work / "other", "2.40.4")
    other_root = work / "other-version"
    expect(
        "an install refuses a mold that gives a different version, with the status 2, and adds nothing",
        refused(lambda: install.install("mold", other_root, copy_fetch, planted_mold_table(other)), 2)
        and sorted(child.name for child in other_root.iterdir()) == [],
    )


# ── A source of the bench with no network ──────────────────────────


def planted_source_archive(directory: Path, files: tuple[str, ...], tops: tuple[str, ...],
                           compression: Literal["gz", "bz2"] = "gz") -> Path:
    """Write the archive of a stand-in source, and return its path.

    Each top directory of tops holds each file of files, as the archive of a
    commit of GitHub holds the files of the tree under one top directory.  The
    compression is gz, as for the archive of a commit, or bz2, as for the
    release of jemalloc.
    """
    tree = directory / "tree"
    for top in tops:
        for name in files:
            (tree / top / name).parent.mkdir(parents=True, exist_ok=True)
            (tree / top / name).write_text(f"// {name}\n", encoding="utf-8")
    path = directory / f"0123456789abcdef.tar.{compression}"
    mode: Literal["w:gz", "w:bz2"] = "w:gz" if compression == "gz" else "w:bz2"
    with tarfile.open(path, mode) as archive:
        for top in tops:
            archive.add(tree / top, arcname=top)
    return path


def planted_source_table(source: Path) -> install.Pins:
    """Return a pin table with one fluxsort row of each host, with the source and its SHA-256."""
    return pin_table.parse(f"# a planted pin table\nformat 1\npin fluxsort via=archive version=2024-07-27 "
                           f"source=file://{source} sha256={install.sha256_of(source)} | a stand-in\n", "planted")


def source_cases(expect: Expect, work: Path) -> None:
    """Install a planted source of fluxsort, and refuse a source with no license and an archive of two tops."""
    files = install.SOURCE_FILES["fluxsort"]
    good = planted_source_archive(work / "good", files, ("fluxsort-0123456789abcdef",))
    table = planted_source_table(good)
    root = work / "install"
    directory = install.install("fluxsort", root, copy_fetch, table)
    expect(
        "an install of a planted source unpacks its one top directory, checks its files and stamps it, and the "
        "name of its directory holds the word source",
        all((directory / name).is_file() for name in files)
        and (directory / install.STAMP).read_text() == f"2024-07-27 {install.sha256_of(good)}\n"
        and directory.name == f"fluxsort-2024-07-27-source-{install.sha256_of(good)[:16]}"
        and leftovers(root) == [],
    )
    expect("--print-bin prints the directory src of the source",
           install.program("fluxsort", root, table) == directory / "src")
    released = planted_source_archive(work / "released", files, ("fluxsort-2024-07-27",), "bz2")
    released_root = work / "bzip2"
    released_directory = install.install("fluxsort", released_root, copy_fetch, planted_source_table(released))
    expect(
        "an install of a planted source in a tarball of bzip2, the form of a release of jemalloc, unpacks its one "
        "top directory and checks its files",
        all((released_directory / name).is_file() for name in files) and leftovers(released_root) == [],
    )
    unlicensed =planted_source_archive(work / "unlicensed", files[:-1], ("fluxsort-0123456789abcdef",))
    unlicensed_root = work / "no-license"
    expect(
        "an install refuses a source with no license file, with the status 2, and adds nothing",
        refused(lambda: install.install("fluxsort", unlicensed_root, copy_fetch, planted_source_table(unlicensed)),
                2)
        and sorted(child.name for child in unlicensed_root.iterdir()) == [],
    )
    doubled = planted_source_archive(work / "doubled", files, ("fluxsort-0123", "fluxsort-4567"))
    doubled_root = work / "two-tops"
    expect(
        "an install refuses an archive with two top directories, with the status 2, and adds nothing",
        refused(lambda: install.install("fluxsort", doubled_root, copy_fetch, planted_source_table(doubled)), 2)
        and sorted(child.name for child in doubled_root.iterdir()) == [],
    )


# ── A tool of via=pip with no network ──────────────────────────────


def planted_wheel(directory: Path, version: str) -> Path:
    """Write the wheel of a stand-in ruff with a program that gives VERSION, and return its path."""
    name = f"ruff-{version}"
    files = {
        f"{name}.dist-info/METADATA": f"Metadata-Version: 2.1\nName: ruff\nVersion: {version}\n",
        f"{name}.dist-info/WHEEL": "Wheel-Version: 1.0\nGenerator: planted\nRoot-Is-Purelib: true\nTag: py3-none-any\n",
        f"{name}.data/scripts/ruff": f'#!/bin/sh\necho "ruff {version}"\n',
    }
    record = "".join(f"{path},,\n" for path in (*files, f"{name}.dist-info/RECORD"))
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / f"{name}-py3-none-any.whl"
    with zipfile.ZipFile(path, "w") as archive:
        for member, text in files.items():
            entry = zipfile.ZipInfo(member)
            # The type and the mode of the entry, as the wheel of ruff gives them.  pip gives a script its mode bit
            # only when the entry is a regular file with a mode bit.
            entry.external_attr = (stat.S_IFREG | (0o755 if "/scripts/" in member else 0o644)) << 16
            archive.writestr(entry, text)
        archive.writestr(f"{name}.dist-info/RECORD", record)
    return path


def planted_pip_table(source: Path, digest: str, version: str = "9.9.9") -> install.Pins:
    """Return a pin table with one ruff of via=pip for this host, with the source and the digest."""
    return planted_table(source, digest, "ruff", "pip", version)


def pip_cases(expect: Expect, work: Path) -> None:
    """Install a planted wheel with pip, and refuse an incorrect digest and a tool of a different version."""
    table = pin_table.load()
    mypy_pin = install.pin_of(install.TOOLS["mypy"], table, "linux-x86_64")
    pins = install.required_pins("mypy", install.MYPY_REQUIRES, mypy_pin, table)
    text = install.requirements(pins)
    expect("the requirements file of mypy names each pin with its URL and its SHA-256",
           [pin.name for pin in pins] == ["mypy", *install.MYPY_REQUIRES]
           and all(f"{pin.name} @ {pin.source} --hash=sha256:{pin.digest}\n" in text for pin in pins))
    directory = install.directory_of(install.TOOLS["mypy"], mypy_pin, work, table)
    expect("the directory of mypy has the digest tag of all its pins, and not of the pin of mypy only",
           directory.name.startswith(f"mypy-{mypy_pin.version}-x86_64-")
           and not directory.name.endswith(mypy_pin.digest[:16]))
    expect("a tool that requires a pin that the table does not hold is refused with the status 4",
           refused(lambda: install.required_pins("mypy", ("absent-package",), mypy_pin, table), 4))
    expect("the version check of mypy accepts the compiled pinned version, and rejects a mypy of pure Python",
           not refused(lambda: install.check_mypy_version("mypy 2.4.0 (compiled: yes)", "2.4.0"))
           and refused(lambda: install.check_mypy_version("mypy 2.4.0 (compiled: no)", "2.4.0"), 2))
    if pin_table.host_platform() not in install.TOOLS["ruff"].slugs:
        expect("the install cases of pip need a host platform of ruff", True)
        return
    good = planted_wheel(work / "wheels" / "good", "9.9.9")
    root = work / "install"
    installed = install.install("ruff", root, copy_fetch, planted_pip_table(good, install.sha256_of(good)))
    expect("pip installs a planted wheel with its SHA-256 into the site directory, and the install stamps it",
           (installed / install.SITE / "bin" / "ruff").is_file()
           and (installed / install.STAMP).read_text() == f"ruff 9.9.9 {install.sha256_of(good)}\n"
           and leftovers(root) == [])
    wrong_root = work / "wrong-digest"
    expect("pip refuses a wheel whose SHA-256 is not the digest of its pin, with the status 2, and installs nothing",
           refused(lambda: install.install("ruff", wrong_root, copy_fetch, planted_pip_table(good, "0" * 64)), 2)
           and sorted(child.name for child in wrong_root.iterdir()) == [])
    other = planted_wheel(work / "wheels" / "other", "9.9.8")
    other_root = work / "other-version"
    expect("an install refuses a ruff that gives a version that is not the pin, with the status 2, and adds nothing",
           refused(lambda: install.install("ruff", other_root, copy_fetch,
                                           planted_pip_table(other, install.sha256_of(other), "9.9.9")), 2)
           and sorted(child.name for child in other_root.iterdir()) == [])


# ── The build of CMake with no network ─────────────────────────────

# The bootstrap of a stand-in CMake.  Its build gives the two programs the version of the file version.txt.
PLANTED_BOOTSTRAP = """#!/bin/sh
for word; do
  case "$word" in
    --prefix=*) prefix="${word#--prefix=}" ;;
  esac
done
version="$(cat "$(dirname "$0")/version.txt")"
mkdir bin
for name in cmake ctest; do
  printf '#!/bin/sh\\necho "%s version %s"\\n' "$name" "$version" > "bin/$name"
  chmod 755 "bin/$name"
done
cat > build.ninja <<END
rule install
  command = mkdir -p $prefix && cp -r bin $prefix/
build all: phony
build install: install
default all
END
"""


def planted_cmake_archive(directory: Path) -> Path:
    """Write the archive of a stand-in CMake whose file version.txt gives the version 9.9.8, and return its path."""
    top = directory / "cmake-9.9.9"
    top.mkdir(parents=True)
    (top / "version.txt").write_text("9.9.8\n", encoding="utf-8")
    (top / "bootstrap").write_text(PLANTED_BOOTSTRAP, encoding="utf-8")
    (top / "bootstrap").chmod(0o755)
    path = directory / "cmake-9.9.9.tar.gz"
    with tarfile.open(path, "w:gz") as archive:
        archive.add(top, arcname=top.name)
    return path


def planted_patch(directory: Path, before: str, after: str) -> Path:
    """Write a directory with one patch of version.txt from a version to a different one, and return it."""
    directory.mkdir()
    (directory / "0001-change-the-version.patch").write_text(
        f"The cause of the patch.\n---\ndiff --git a/version.txt b/version.txt\n--- a/version.txt\n"
        f"+++ b/version.txt\n@@ -1 +1 @@\n-{before}\n+{after}\n", encoding="utf-8")
    return directory


def cmake_cases(expect: Expect, work: Path) -> None:
    """Build a planted CMake, and tell its programs from a CMake with no patch or with a different one.

    The source gives the version 9.9.8, and its patch gives the version of the
    pin, so a build with no patch never passes the check of the version.
    """
    source = planted_cmake_archive(work / "source")
    digest = install.sha256_of(source)
    table = pin_table.parse(f"# a planted pin table\nformat 1\npin cmake via=archive version=9.9.9 "
                            f"source=file://{source} sha256={digest} | a stand-in\n", "planted")
    good = planted_patch(work / "good", "9.9.8", "9.9.9")
    repository = work / "repository"
    repository.mkdir()
    git.init(repository)
    root = repository / "tools"
    with mock.patch.object(cmake_facts, "PATCHES", str(good)), environment(DESTDIR=str(work / "elsewhere")):
        directory = install.install("cmake", root, copy_fetch, table)
        patch = good / "0001-change-the-version.patch"
        expect("an install of cmake applies the patch also inside a repository, builds the source and installs it, and "
               "the DESTDIR of the caller moves nothing",
               install.run_program([str(directory / "bin" / "cmake")]) == (0, "cmake version 9.9.9\n")
               and leftovers(root) == [] and not (work / "elsewhere").exists())
        expect("the stamp of cmake names the source, the patch with its SHA-256 and the words of the configure",
               (directory / install.STAMP).read_text()
               == f"9.9.9 {digest}\npatch {patch.name} {install.sha256_of(patch)}\n"
                  f"configure {' '.join(cmake_facts.WORDS)}\n")
        expect("the name of the directory of cmake holds the word build, and not the digest tag of the source",
               directory.name.startswith("cmake-9.9.9-build-") and not directory.name.endswith(digest[:16]))
        expect("a second install keeps the build", install.install("cmake", root, copy_fetch, table) == directory)
        link = work / "ctest"
        link.symlink_to(directory / "bin" / "ctest")
        expect("a program of the install has no problem, also through a symlink",
               install.program_problem("cmake", directory / "bin" / "cmake", table) is None
               and install.program_problem("cmake", link, table) is None)
        plain = write_stand_in(work / "plain", "9.9.9", "")
        expect("a cmake of the same version with no stamp is not of the install",
               install.program_problem("cmake", plain / "bin" / "cmake", table) is not None)
    with mock.patch.object(cmake_facts, "PATCHES", str(planted_patch(work / "changed", "9.9.8", "9.9.7"))):
        tool = install.TOOLS["cmake"]
        expect("a change of a patch gives a new directory, and the old install is not of the pin any more",
               install.directory_of(tool, install.pin_of(tool, table), root, table) != directory
               and install.program_problem("cmake", directory / "bin" / "cmake", table) is not None)
        expect("an install refuses a build that gives a different version, with the status 2, and adds nothing",
               refused(lambda: install.install("cmake", root, copy_fetch, table), 2)
               and [child.name for child in root.iterdir()] == [directory.name])
    with mock.patch.object(cmake_facts, "PATCHES", str(planted_patch(work / "foreign", "1.0.0", "9.9.9"))):
        expect("an install refuses a patch that does not apply, with the status 2, and adds nothing",
               refused(lambda: install.install("cmake", root, copy_fetch, table), 2)
               and [child.name for child in root.iterdir()] == [directory.name])


# Runs the file of a master with its words, and prints PATH of the process at its end.
PATH_AT_END = ("import atexit, os, runpy, sys; atexit.register(lambda: print('PATH', os.environ['PATH'])); "
               "sys.argv = sys.argv[1:]; runpy.run_path(sys.argv[0], run_name='__main__')")
# Each master with words that print PATH of its process: the help of a subcommand of the loop, and a module of the
# tests.  The help writes no file.  `loop heavy` takes a lock file of the host, and the farm refuses a write there.
PATH_COMMANDS = {
    "loop": ("-c", PATH_AT_END, str(LOOP), "gaps", "--help"),
    "guard": (str(GUARD), "selftest", "tests.setup.test_install", "--print-path"),
}


def path_cases(expect: Expect, work: Path) -> None:
    """Hold the place of the pinned CMake in PATH of the masters, with a planted tools directory."""
    table = pin_table.load()
    tool = install.TOOLS["cmake"]
    tools = work / "cache" / "crucible" / "tools"
    directory = install.directory_of(tool, install.pin_of(tool, table), tools, table)
    expect("the small module of the masters gives the directory that the install gives",
           cmake_facts.pinned_directory(str(tools)) == str(directory))

    def preferred(*given: str) -> list[str]:
        """Return the directories of PATH after the call of the masters, for the directories of a caller."""
        with environment(XDG_CACHE_HOME=str(work / "cache"), PATH=os.pathsep.join(given)):
            cmake_facts.prefer_pinned()
            return os.environ["PATH"].split(os.pathsep)

    pinned = str(directory / "bin")
    expect("with no install, PATH stays", preferred("/usr/bin", "/bin") == ["/usr/bin", "/bin"])
    write_stand_in(directory, "9.9.9", "a stamp\n")
    wanted = [pinned, "/usr/bin", "/bin"]
    expect("an install comes first, and the rest stays", preferred("/usr/bin", "/bin") == wanted)
    expect("an install that PATH holds already comes first, one time",
           preferred("/usr/bin", pinned, "/bin") == wanted and preferred(*wanted) == wanted)
    with mock.patch.object(cmake_facts, "PINS", str(work / "absent.txt")):
        expect("with no pin table, PATH stays", preferred("/usr/bin", "/bin") == ["/usr/bin", "/bin"])
    for name, words in PATH_COMMANDS.items():
        with environment(XDG_CACHE_HOME=str(work / "cache"), PATH=os.pathsep.join(wanted[1:])):
            _, output = install.run_program([sys.executable, *words])
        line = next((line for line in output.splitlines() if line.startswith("PATH ")), "")
        expect(f"the master {name} puts the install first: {line}", line == f"PATH {os.pathsep.join(wanted)}")


# ── The build of AFL++ ─────────────────────────────────────────────


def planted_compiler(path: Path, identity: str) -> Path:
    """Write a planted g++ whose `-v` writes the identity to the standard error, and return it."""
    path.write_text(f"#!{sys.executable} -I\nimport sys\nsys.stderr.write({identity!r})\n", encoding="utf-8")
    path.chmod(0o755)
    return path


def built_cases(expect: Expect, work: Path) -> None:
    """Check the built tool AFL++: its pin, its directory and stamp from the patched GCC, and its check (the built tools)."""
    tool = install.TOOLS["aflplusplus"]
    pin = install.pin_of(tool, pin_table.load())
    expect("the pin of AFL++ is the archive of one commit of AFL++, which serves each host, with its SHA-256",
           pin.platform == "" and len(pin.digest) == 64
           and pin.source.startswith("https://github.com/AFLplusplus/AFLplusplus/archive/"))
    first = replace(tool, identity=lambda: "gcc one\n")
    second = replace(tool, identity=lambda: "gcc two\n")
    table = pin_table.load()
    expect("a new build of the patched GCC gives AFL++ a new directory, and one GCC gives one directory",
           install.directory_of(first, pin, work, table) != install.directory_of(second, pin, work, table)
           and install.directory_of(first, pin, work, table) == install.directory_of(first, pin, work, table))
    with environment(CRUCIBLE_CXX=str(work / "absent" / "g++-16p")):
        expect("with no patched GCC, the identity of AFL++ is refused with the status UNSUPPORTED",
               refused(install.compiler_identity, install.UNSUPPORTED))
    compiler = planted_compiler(work / "g++-16p", "gcc version 16.2.1 (planted one)\n")
    stamped = work / "stamped"
    stamped.mkdir()
    with environment(CRUCIBLE_CXX=str(compiler)):
        identity = install.compiler_identity()
        (stamped / install.STAMP).write_text(install.afl_stamp(pin, "build", table), encoding="utf-8")
        is_matched = install.afl_stamp_matches(stamped, pin, "build", table) is None
    planted_compiler(compiler, "gcc version 16.2.1 (planted two)\n")
    with environment(CRUCIBLE_CXX=str(compiler)):
        problem = install.afl_stamp_matches(stamped, pin, "build", table)
    expect("the identity of the GCC is the output of -v, and the stamp of AFL++ names the pin and that GCC",
           identity == "gcc version 16.2.1 (planted one)\n" and is_matched)
    expect("a stamp of an earlier build of the patched GCC does not match, so the install builds AFL++ again",
           problem is not None and "patched GCC" in problem)
    expect("the check of AFL++ refuses a directory with no programs and no plugin",
           refused(lambda: install.verify_afl(work / "empty", pin, table), install.NOT_PINNED))


def main(argv: list[str]) -> int:
    """Run each case, and print one line for each.  With --print-path, print PATH of this process only (path_cases()).

    Returns:
        0 when each case holds, 1 when a case fails, 2 for a usage error
    """
    if argv == ["--print-path"]:
        print("PATH", os.environ["PATH"])
        return 0
    if argv:
        print("usage: guard selftest tests.setup.test_install", file=sys.stderr)
        return 2
    failures: list[str] = []

    def expect(name: str, holds: bool) -> None:
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="test-install-") as scratch:
        work = Path(scratch)
        for group, cases in (("directories", directory_cases), ("checks", check_cases), ("wheels", wheel_cases),
                             ("tarballs", tarball_cases), ("sources", source_cases), ("pip", pip_cases),
                             ("cmake", cmake_cases), ("path", path_cases), ("built", built_cases)):
            (work / group).mkdir()
            cases(expect, work / group)
    if failures:
        print(f"tests.setup.test_install: FAILED, {len(failures)} case(s) did not hold")
        return 1
    print("tests.setup.test_install: every case holds.")
    return 0
