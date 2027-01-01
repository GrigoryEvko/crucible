"""setup install — install each pinned tool, and find the program of an installed tool.

usage:
    setup install [TOOL]...           install each TOOL, by default tree-sitter, cmake, mold and merge-driver
    setup install --print-bin TOOL    print the program of an installed TOOL.  No network
    setup install --print-dir TOOL    print the install directory of TOOL, also when it is absent.  No network

Tools
    tree-sitter  The tree-sitter kit (the pins tree-sitter-kit,
                 tree-sitter-runtime and tree-sitter-grammar of utils/pins.txt):
                 the CLI of the runtime fork and the C++ grammar fork.  The
                 runtime fork declares the grammar ABI 1019, and no upstream
                 runtime loads such a grammar.  So the CLI of the kit is the
                 only program that can read the grammar, and each AST gate
                 calls it.  --print-bin prints bin/tree-sitter of the kit.
    cmake        The cmake and the ctest of the pin cmake: the release source
                 of CMake with the patches of utils/toolchain/cmake/patches/,
                 built on this host (the built tools).  --print-bin prints
                 the bin directory.
    mold         The linker mold (the pin mold): the tarball of a release of
                 mold.  Each link of the tree gives the compiler -fuse-ld=mold
                 and -B with the bin directory of the install
                 (cmake/Linker.cmake).  GCC then runs the link ld.mold of
                 that directory.  --print-bin prints the bin directory.
    oracle       The toolchain of the crash-stop oracle of the session oracle
                 (the pins temurin-jdk, sbt and mcrl2), which
                 assay.setup.oracle installs into the cache of the oracle.
    merge-driver The configuration of the merge driver of git that merges
                 the generated files by their rows (assay.loop.merge).  It
                 downloads nothing.  assay.setup.merge_driver writes its two
                 keys into the configuration that each work tree of the
                 repository shares, and prints them.  A second run writes
                 nothing.
    mypy         The type checker of the rule types (the pin mypy and the
                 pins of its packages: ast-serialize, librt, mypy-extensions,
                 pathspec and typing-extensions).
                 --print-bin prints the site directory of the packages.  The
                 rule starts mypy with `python3 -I -S` and that directory
                 first in sys.path.
    ruff         The linter and the formatter of the rule python-lint (the pin
                 ruff).  --print-bin prints the binary.
    clang-format The formatter of the rule clang-format (the pin
                 clang-format): the binary of the wheel of clang-format on
                 PyPI.  The install unpacks the zip file of the wheel with no
                 pip.  --print-bin prints the binary.
    fluxsort     The source of fluxsort and quadsort of scandum (the pin
                 fluxsort): the stable comparator sorts of the state of the
                 art, which the reference rows of bench_core_sort measure.
                 --print-bin prints the directory src of the source.
    x86-simd-sort
                 The source of x86-simd-sort of numpy (the pin
                 x86-simd-sort): the vector sorts that bench_core_sort takes
                 as the speed roof of a sort by a key.  --print-bin prints the
                 directory src of the source.
    rapidhash    The source of rapidhash of Nicolas De Carli (the pin
                 rapidhash): the hash of a short byte string of the state of
                 the art, which the reference rows of bench_reflect measure.
                 --print-bin prints the top directory of the source.
    rigtorp-spscqueue
                 The source of SPSCQueue of Erik Rigtorp (the pin
                 rigtorp-spscqueue): the queue of one producer and one
                 consumer of the state of the art, which the reference rows of
                 the SPSC ring in bench_thread_scaling measure.  --print-bin
                 prints the directory include of the source.
    rigtorp-mpmcqueue
                 The source of MPMCQueue of Erik Rigtorp (the pin
                 rigtorp-mpmcqueue): the queue with a turn word in each slot,
                 which the reference rows of the MPSC ring in
                 bench_thread_scaling measure.  --print-bin prints the
                 directory include of the source.
    moodycamel-concurrentqueue
                 The release source of ConcurrentQueue of Cameron Desrochers
                 (the pin moodycamel-concurrentqueue): the queue of many
                 producers with one sub-queue for each producer token, which
                 the reference rows of the merge form in bench_thread_scaling
                 measure.  --print-bin prints the top directory of the source.
    blake3       The source of the official BLAKE3 (the pin blake3): the C and
                 the assembly of the keyed hash, which the reference rows of
                 bench_keyed_hash measure.  --print-bin prints the directory c
                 of the source.
    jemalloc     The release source of jemalloc (the pin jemalloc), with its
                 configure script: the allocator that the reference rows of
                 bench_alloc_scaling measure.  --print-bin prints the top
                 directory of the source.
    mimalloc     The source of mimalloc of Microsoft (the pin mimalloc): the
                 allocator that the reference rows of bench_alloc_scaling
                 measure.  --print-bin prints the top directory of the source.
    snmalloc     The source of snmalloc of Microsoft (the pin snmalloc): the
                 allocator that the reference rows of bench_alloc_scaling
                 measure.  --print-bin prints the directory src of the source.
    core-math    The source of CORE-MATH (the pin core-math): the correctly
                 rounded exp, log and erf of float and double, the oracle of
                 the sweep of include/fixy/fp/ and a reference of its bench.
                 --print-bin prints the top directory of the source.
    gmp          The release source of GMP (the pin gmp), with its configure
                 script, which the bench presets build for MPFR.  --print-bin
                 prints the top directory of the source.
    mpfr         The release source of MPFR (the pin mpfr), with its
                 configure script: the oracle of arbitrary precision that
                 measures the error of the double functions of
                 include/fixy/fp/ in the sweep.  --print-bin prints the top
                 directory of the source.
    mpmath       The package mpmath (the pin mpmath), which
                 utils/tools/fp_tables.py imports to compute the tables of
                 include/fixy/fp/.  --print-bin prints the site directory.
    sleef        The source of SLEEF (the pin sleef): the vector math library
                 that the reference rows of bench_fp_elementary measure.
                 --print-bin prints the top directory of the source.
    sail         The release of the Sail compiler with its own z3 and its C
                 runtime (the pin sail), which `setup sail-x86` runs to
                 generate the model of x86-64 (assay.setup.sail_x86).
                 --print-bin prints the bin directory.
    aflplusplus  The AFL++ tools of the nightly fuzz campaigns (the pin
                 aflplusplus), built from their source for the patched GCC
                 (the built tools).  --print-bin prints the bin directory,
                 which `loop fuzz` reads (assay.loop.fuzz).
    No tool comes from PATH, because a program of PATH is an input that no pin
    holds.  The builds of aflplusplus and cmake run the shell and the make or
    the ninja of the host, as the build of the patched GCC does.

Built tools
    aflplusplus and cmake are builds of their pinned source on this host.  A
    Tool with `identity` is a built tool.  The text of identity() names what
    the pin does not hold.  Its SHA-256 goes into the name of the directory,
    and its text or its SHA-256 goes into the stamp.  So a change of it needs
    a new install, and the old directory stays until the rule of the section
    Bound removes it.  Use `loop heavy -- ... setup install TOOL` to bound the
    jobs of a build.

    cmake: the install applies each patch of utils/toolchain/cmake/patches/
    to the release source in name sequence, and the head of a patch gives its
    cause.  Then `bootstrap` of the source builds a small CMake with the
    compiler and the ninja of the host, and the small CMake configures the
    whole one with the words of CMAKE_WORDS.  The build has no OpenSSL, so its
    cmake and its ctest read no https address, and no command of the tree
    gives them one.  The patched cmake gives the version line of the release,
    so each check of the version accepts it.  Only the stamp tells it from a
    CMake with no patch.  The stamp holds the version and the SHA-256 of the
    source, one line `patch NAME SHA256` for each patch, and the words of the
    configure (cmake_identity()).  cmake/CMakePin.cmake and assay.setup.pins
    read the stamp of a cmake or a ctest that runs (program_problem()).

    aflplusplus: the GCC plugin of AFL++ loads only into the GCC whose plugin
    headers built it: it refuses a GCC with a different version, date or
    configuration.  So the install builds AFL++ with the patched GCC of the
    toolchain file
    (toolchain_compilers() of assay.setup.gcc), with no LLVM mode and no
    Python mode.  It runs `make all` and then `make install` into the staging
    directory, with AFL_CC and AFL_CXX of that GCC, so the own test of the
    build compiles with it.  The output of `g++-16p -v` names that GCC
    (compiler_identity()), so a new build of the patched GCC needs a new
    install of AFL++.  The check
    compiles a probe unit with afl-g++-fast and that GCC, which fails when
    the plugin and the GCC disagree.  afl-cc finds the plugin in ../lib/afl
    beside its own program, so the directory works at each path.

Sources of the bench
    fluxsort, x86-simd-sort, rapidhash, rigtorp-spscqueue, rigtorp-mpmcqueue,
    blake3, mimalloc and snmalloc are rows of via=archive with no platform: the
    archive of GitHub of one commit, which serves each host.  jemalloc is the
    archive of a release, because only a release holds the configure script
    that its build runs.  moodycamel-concurrentqueue is the archive of the tag
    of a release, and it serves each host too.  The unpack reads a tarball of gzip or of bzip2.
    Only the bench presets compile their headers and sources
    (bench/CMakeLists.txt), and the product links none of their code.  The C
    and the assembly of blake3, mimalloc and jemalloc are the sources of the C
    and ASM languages, which only bench/CMakeLists.txt enables.  The row of
    each source names its license.

Pip tools
    mypy and ruff are rows of via=pip.  The install writes the file
    `requirements.txt` of pip with the URL and the SHA-256 of each pin of the
    tool.  The file is in a temporary directory that the install removes
    after it.  Then this Python runs pip with `--require-hashes`, `--no-index`
    and `--only-binary :all:`.  pip installs each wheel into the site
    directory of the staging directory.  pip refuses a download with a
    different SHA-256, and a package that the file does not hold.  The tool
    goes into the tools directory, and not into the Python of the user.

Fail-closed pinning
    The download must have the SHA-256 of its pin.  The install does not read
    a SHA256SUMS file of a release: a release that uploads an asset again
    uploads its SHA256SUMS again, so the file shows only that the two agree.
    After the unpack, the kit must give the pinned lineage in MANIFEST.txt
    and parse a fixture that only the fork parses, and cmake and ctest must
    give their pinned version.  mold and its link ld.mold must give
    the pinned version.  mypy must give its pinned version
    and the word that its compiled wheel gives, and ruff and clang-format must
    give their pinned version.  A source of the bench must unpack to one top
    directory that holds the headers of the bench and its license file.  A
    failure at each step installs nothing.

Directories
    Each tool lives in the tools directory of assay.core.cache (tools_root()),
    outside each checkout, so each checkout, each work tree and the warm tree
    of the gate use one install.  The name of the directory of a tool holds
    its pinned version, its platform and the first 16 hexadecimal digits of
    its pinned SHA-256, so two pins never share a directory.  A tool with
    more pins, such as mypy, has the digits of the SHA-256 of the name and the
    digest of each of its pins.  An install
    unpacks into a staging directory under the tools directory, and it moves
    the verified directory into place with one rename.  A rename never
    replaces a directory that holds a tool, so a process that uses a tool
    never sees it change.  The file .crucible-pin of a directory is its
    stamp: the install writes it last, so a directory with no stamp is an
    install that did not complete.

Bound
    A use of a tool touches .last-use in its directory when the last touch is
    more than one hour old.  An install removes each other directory of the
    same tool that no run used for UNUSED_DAYS days, so a checkout on an older
    pin keeps its tool.  It also removes a staging directory that a stopped
    install left for more than one day.

On a CI runner
    With GITHUB_PATH set, an install of the kit or of cmake appends its bin
    directory to that file, so each later step of the job finds the program.

Exit status: 0 on success; 2 when a download or an install does not meet its
pin, and then nothing is installed; 3 when a tool is absent and the mode does
not install it; 4 when the host has no pinned download, or a necessary program
is absent.

`guard selftest tests.setup.test_install` does a test of the module.
"""

import functools
import hashlib
import os
import shutil
import sys
import tempfile
import time
import urllib.parse
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

from assay.core import cache, git, proc
from assay.core import pins as pin_table
from assay.core.paths import REPO_ROOT
from assay.setup import gcc as patched_gcc

OK = 0
NOT_PINNED = 2
ABSENT = 3
UNSUPPORTED = 4
# The days of no use after which an install removes the directory of a tool.
UNUSED_DAYS = 14
# A use touches .last-use when the last touch is older than this.
USE_INTERVAL_S = 3600.0
# A staging or a retired directory with no change for this period is the remains of an install that stopped.
STAGING_MAX_AGE_S = 86400.0
# The time limit of one download, and the attempts of it.
DOWNLOAD_TIMEOUT_S = 300.0
DOWNLOAD_ATTEMPTS = 4
# The time limit of one run of an installed program.
PROGRAM_TIMEOUT_S = 120.0
STAMP = ".crucible-pin"
LAST_USE = ".last-use"
STAGING_PREFIX = ".staging."
RETIRED_PREFIX = ".retired."
# The name of the configuration of the merge driver of git, which needs no download (assay.setup.merge_driver).
MERGE_DRIVER = "merge-driver"
DEFAULT_TOOLS = ("tree-sitter", "cmake", "mold", MERGE_DRIVER)
INSTALL_COMMAND = "python3 utils/bin/setup install"

# The fixture that only the fork of the kit parses: a conditional inside an argument list.  The upstream
# grammar reports an error node there, and the fork reports the conditional.
KIT_FIXTURE = "void g(int);\nvoid f() {\n    g(\n#ifdef A\n        1\n#else\n        2\n#endif\n    );\n}\n"
# The options of pip for a tool of via=pip (the pip tools): no configuration file and no environment of pip, no index,
# a hash for each package, wheels only, no cache, and no warning about the packages of the Python that runs pip.
PIP_OPTIONS = ("--isolated", "--no-index", "--require-hashes", "--only-binary", ":all:", "--no-cache-dir",
               "--disable-pip-version-check", "--no-input", "--no-warn-conflicts")
# The time limit of one run of pip.
PIP_TIMEOUT_S = proc.TOOL_S
# The error of a Python with no pip, in the output of `python3 -m pip`.
NO_PIP = "No module named pip"
# The directory of a tool of via=pip that holds its packages.
SITE = "site"
# The start of mypy from the site directory that is the first argument: `python3 -I -S -c MYPY_START SITE ARG...`.
MYPY_START = ("import sys; sys.path.insert(0, sys.argv.pop(1)); sys.argv[0] = 'mypy'; "
              "from mypy.__main__ import console_entry; console_entry()")

# The rows of a pin table.
type Pins = tuple[pin_table.Pin, ...]


class InstallError(Exception):
    """A tool does not meet its pin, is absent, or has no pin for the host.  `status` is the exit status."""

    def __init__(self, message: str, status: int) -> None:
        """Keep the message and the exit status."""
        super().__init__(message)
        self.status = status


# ── The directories (the sections Directories and Bound) ───────────


def digest_tag(digest: str) -> str:
    """Return the part of a SHA-256 that the name of a tool directory holds."""
    return digest[:16]


def publish(staging: Path, final: Path) -> bool:
    """Move a verified staging directory to its final path with one rename, and return whether it moved.

    The rename fails when another install put a tool there first, and then the
    function changes nothing.
    """
    try:
        os.rename(staging, final)
    except OSError:
        return False
    return True


def retire(directory: Path, root: Path) -> bool:
    """Move a directory that fails its check out of its path, so an install can put a verified one there.

    Returns:
        False when the directory is gone already, because another install moved it
    """
    aside = Path(tempfile.mkdtemp(prefix=RETIRED_PREFIX, dir=root))
    try:
        os.rename(directory, aside)
    except OSError:
        aside.rmdir()
        return False
    shutil.rmtree(aside, ignore_errors=True)
    return True


def mark_used(directory: Path, now: float | None = None) -> None:
    """Touch .last-use of a tool directory when the last touch is more than one hour old.

    A directory that the user cannot write keeps no record, and the call still succeeds.
    """
    marker = directory / LAST_USE
    moment = time.time() if now is None else now
    try:
        if moment - marker.stat().st_mtime <= USE_INTERVAL_S:
            return
    except OSError:
        pass
    try:
        marker.touch()
        os.utime(marker, (moment, moment))
    except OSError:
        pass


def prune(root: Path, prefix: str, keep: Path, now: float | None = None) -> list[Path]:
    """Remove each directory of one tool, other than keep, that no run used for UNUSED_DAYS days.

    Then remove each staging and retired directory with no change for one day.
    Each removal stays inside the tools directory.

    Complexity: one stat of each directory of the tools directory.

    Returns:
        The removed directories
    """
    moment = time.time() if now is None else now
    removed: list[Path] = []
    try:
        children = sorted(root.iterdir())
    except OSError:
        return removed
    for child in children:
        if not child.is_dir() or child == keep:
            continue
        name = child.name
        if name.startswith(prefix):
            marker = child / LAST_USE
            stamp = marker if marker.exists() else child
            if moment - stamp.stat().st_mtime >= UNUSED_DAYS * 86400.0:
                shutil.rmtree(child, ignore_errors=True)
                removed.append(child)
                print(f"setup install: removed {child}, which no run used for {UNUSED_DAYS} days", file=sys.stderr)
        elif name.startswith((STAGING_PREFIX, RETIRED_PREFIX)):
            if moment - child.stat().st_mtime >= STAGING_MAX_AGE_S:
                shutil.rmtree(child, ignore_errors=True)
                removed.append(child)
    return removed


def sha256_of(path: Path) -> str:
    """Return the SHA-256 of a file in lowercase hexadecimal.  Complexity: linear in the size of the file."""
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def download(url: str, target: Path) -> None:
    """Download one file, with DOWNLOAD_ATTEMPTS attempts.

    Raises:
        InstallError: If each attempt fails
    """
    import urllib.request

    problem = ""
    for attempt in range(DOWNLOAD_ATTEMPTS):
        if attempt:
            time.sleep(min(2.0 ** attempt, 8.0))
        try:
            with urllib.request.urlopen(url, timeout=DOWNLOAD_TIMEOUT_S) as response, open(target, "wb") as handle:
                shutil.copyfileobj(response, handle, 1 << 20)
            return
        except OSError as error:
            problem = str(error)
    raise InstallError(f"the download of {url} fails: {problem}", UNSUPPORTED)


def run_program(argv: list[str], environment: dict[str, str] | None = None, with_errors: bool = False,
                timeout_s: float = PROGRAM_TIMEOUT_S, cwd: Path | None = None) -> tuple[int, str]:
    """Run an installed program or a step of a build, and return its exit status and its output.

    With with_errors, the output holds the errors of the program too.  A
    program that cannot start or that runs past its time limit gives the
    status 127.  `cwd` is its working directory, by default the one of this
    process.
    """
    try:
        completed = proc.run(proc.Command(argv, timeout_s=timeout_s, env=environment, cwd=cwd,
                                          stderr=proc.Output.MERGE if with_errors else proc.Output.DISCARD))
    except proc.ToolFailed as error:
        return 127, str(error)
    return completed.exit, completed.out


def is_executable(path: Path) -> bool:
    """Whether a path is a file that the user can run."""
    return path.is_file() and os.access(path, os.X_OK)


def stamp_fields(path: Path) -> dict[str, str]:
    """Return the first word and the rest of each line of a stamp or a manifest, or nothing when it cannot be read."""
    try:
        text = path.read_text(encoding="utf-8")
    except OSError:
        return {}
    fields: dict[str, str] = {}
    for line in text.splitlines():
        parts = line.split(maxsplit=1)
        if parts and parts[0] not in fields:
            fields[parts[0]] = parts[1].strip() if len(parts) > 1 else ""
    return fields


def export_github_path(directory: Path, tool: str) -> None:
    """Append a bin directory to the file of GITHUB_PATH, when the variable is set."""
    target = os.environ.get("GITHUB_PATH", "")
    if target:
        with open(target, "a", encoding="utf-8") as handle:
            handle.write(f"{directory}\n")
        print(f"setup install {tool}: appended {directory} to GITHUB_PATH.", file=sys.stderr)


# ── The tools ──────────────────────────────────────────────────────


@dataclass(frozen=True, slots=True)
class Tool:
    """One tool of the tools directory: its pin, the parts of its directory name and its checks.

    The name of a directory of the tool is PREFIX, the pinned version, the
    word of the platform in `slugs` and the digest tag, divided by hyphens.
    `verify` checks a directory that holds the unpacked tool, and `unpack`
    moves the download into a directory to publish.  `program` gives what
    --print-bin prints.  A tool with `exports_bin` gives its bin directory to
    GITHUB_PATH.  `requires` names the pins of the packages of a tool of
    via=pip, other than its own pin (the pip tools).  `identity` gives the
    text that names what the pin of a built tool does not hold, or is None
    (the built tools).
    """

    name: str
    pin: str
    prefix: str
    slugs: dict[str, str]
    verify: Callable[[Path, pin_table.Pin, Pins], None]
    unpack: Callable[[Path, Path, pin_table.Pin], Path]
    stamp: Callable[[pin_table.Pin, str, Pins], str]
    stamp_matches: Callable[[Path, pin_table.Pin, str, Pins], str | None]
    program: Callable[[Path], Path]
    exports_bin: bool
    requires: tuple[str, ...] = ()
    identity: Callable[[], str] | None = None

    def slug(self, pin: pin_table.Pin) -> str:
        """Return the word of the platform of a pin in the name of a directory."""
        return self.slugs[pin.platform]

    def directory_name(self, pin: pin_table.Pin, digest: str) -> str:
        """Return the name of the directory of the tool of a pin, with the SHA-256 of tool_digest()."""
        return f"{self.prefix}{pin.version}-{self.slug(pin)}-{digest_tag(digest)}"


def pin_of(tool: Tool, table: tuple[pin_table.Pin, ...], platform: str | None = None) -> pin_table.Pin:
    """Return the pin of a tool for a platform, by default for this host.

    Raises:
        InstallError: If the table has no pin of the tool for the platform
    """
    host = pin_table.host_platform() if platform is None else platform
    pin = pin_table.find(table, tool.pin, host)
    if pin is None or pin.platform not in tool.slugs:
        served = ", ".join(sorted(item.platform for item in pin_table.named(table, tool.pin)))
        raise InstallError(f"no pin {tool.pin} serves the platform {host}.  {pin_table.PINS_PATH} pins it for "
                           f"{served or 'no platform'}", UNSUPPORTED)
    return pin


def required_pins(name: str, requires: tuple[str, ...], pin: pin_table.Pin, table: Pins) -> tuple[pin_table.Pin, ...]:
    """Return the pin of a tool and the pin of each of its packages, for the platform of the pin.

    Raises:
        InstallError: If the table has no pin of a package of the tool for the platform
    """
    found = [pin]
    for package in requires:
        required = pin_table.find(table, package, pin.platform)
        if required is None:
            raise InstallError(f"no pin {package}, which {name} requires, serves the platform "
                               f"{pin.platform or 'of each host'} in {pin_table.PINS_PATH}", UNSUPPORTED)
        found.append(required)
    return tuple(found)


def tool_digest(tool: Tool, pin: pin_table.Pin, table: Pins) -> str:
    """Return the SHA-256 that names the directory of a tool (the directories).

    It is the digest of the pin.  For a tool with more pins, it is the
    SHA-256 of the name and the digest of each of its pins.  For a built tool,
    it is the SHA-256 of the digest of the pin and the text of identity()
    (the built tools).

    Raises:
        InstallError: If the table has no pin of a package of the tool, or the compiler of a built tool is absent
    """
    if tool.identity is not None:
        return hashlib.sha256(f"{pin.digest}\n{tool.identity()}".encode()).hexdigest()
    if not tool.requires:
        return pin.digest
    lines = "".join(f"{item.name} {item.digest}\n" for item in required_pins(tool.name, tool.requires, pin, table))
    return hashlib.sha256(lines.encode("utf-8")).hexdigest()


def directory_of(tool: Tool, pin: pin_table.Pin, root: Path, table: Pins) -> Path:
    """Return the directory of the tool of a pin in the tools directory.

    Raises:
        InstallError: If the table has no pin of a package of the tool
    """
    return root / tool.directory_name(pin, tool_digest(tool, pin, table))


# The tree-sitter kit.


# The pins of the runtime and of the grammar of the kit, which give its lineage.
LINEAGE_PINS = ("tree-sitter-runtime", "tree-sitter-grammar")


def kit_lineage(table: tuple[pin_table.Pin, ...]) -> dict[str, str]:
    """Return the lineage that MANIFEST.txt of the kit must give, from the pins of the runtime and the grammar.

    Raises:
        InstallError: If the table has no pin of the runtime or of the grammar
    """
    runtime = pin_table.find(table, LINEAGE_PINS[0], "")
    grammar = pin_table.find(table, LINEAGE_PINS[1], "")
    if runtime is None or grammar is None:
        raise InstallError(f"{pin_table.PINS_PATH} has no pin tree-sitter-runtime or tree-sitter-grammar, which give "
                           f"the lineage of the kit", UNSUPPORTED)
    return {"grammar_commit": grammar.commit, "grammar_abi": grammar.version, "runtime_commit": runtime.commit,
            "runtime_tag": runtime.version}


def verify_lineage(directory: Path, lineage: dict[str, str]) -> None:
    """Make sure that MANIFEST.txt of a kit gives the pinned lineage.

    Raises:
        InstallError: If the manifest is absent, or a field differs from the pin
    """
    manifest = directory / "MANIFEST.txt"
    if not manifest.is_file():
        raise InstallError(f"{directory} has no readable MANIFEST.txt.", NOT_PINNED)
    fields = stamp_fields(manifest)
    wrong = [f"{key} is {fields.get(key) or '<absent>'}, the pin says {value}" for key, value in lineage.items()
             if fields.get(key) != value]
    if wrong:
        raise InstallError(f"the lineage of {directory} does not agree with the pin: {'; '.join(wrong)}.",
                           NOT_PINNED)


def check_fork_parse(output: str) -> None:
    """Make sure that the output of the parse of KIT_FIXTURE is the result of the fork.

    A version string cannot tell the fork from upstream, and this result can.

    Raises:
        InstallError: If the output holds an error node, or no conditional inside the argument list
    """
    if "ERROR" in output or "MISSING" in output:
        raise InstallError("the fixture parse gives an error node.  This CLI is not the fork.", NOT_PINNED)
    if "preproc_ifdef" not in output or "argument_list" not in output:
        raise InstallError("the fixture parse has no conditional inside the argument list.  This CLI is not the "
                           "fork.", NOT_PINNED)


def verify_kit(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that a directory holds a kit of the pinned lineage whose CLI parses the fixture as the fork does.

    Raises:
        InstallError: If a check fails
    """
    if not is_executable(directory / "bin" / "tree-sitter"):
        raise InstallError(f"{directory}/bin/tree-sitter is missing or not executable.", NOT_PINNED)
    verify_lineage(directory, kit_lineage(table))
    with tempfile.TemporaryDirectory(prefix="setup-kit-") as scratch:
        fixture = Path(scratch) / "fixture.cpp"
        fixture.write_text(KIT_FIXTURE, encoding="utf-8")
        status, output = run_program([str(directory / "bin" / "tree-sitter"), "parse", "--lib-path",
                                      str(directory / "lib" / "cpp.so"), "--lang-name", "cpp", str(fixture)],
                                     {"HOME": "/nonexistent"}, with_errors=True)
    if status != 0:
        raise InstallError(f"the CLI of {directory} fails to run the fixture parse:\n{output}", NOT_PINNED)
    check_fork_parse(output)


def unpack_tarball(download_path: Path, staging: Path, pin: pin_table.Pin) -> Path:
    """Unpack a tarball of the kit or of mold into the staging directory, and return its top directory.

    The name of the top directory is the name of the tarball with no suffix .tar.gz.

    Raises:
        InstallError: If the tarball does not unpack to the directory that its name gives
    """
    import tarfile

    with tarfile.open(download_path, "r:gz") as archive:
        archive.extractall(staging, filter="tar")
    top = staging / download_path.name.removesuffix(".tar.gz")
    if not top.is_dir():
        raise InstallError(f"the tarball did not unpack to {top.name}.", NOT_PINNED)
    return top


def kit_stamp(pin: pin_table.Pin, slug: str, table: Pins) -> str:
    """Return the stamp of a kit: the pin, the platform and the lineage."""
    lineage = kit_lineage(table)
    fields = [("tag", pin.version), ("platform", slug), ("sha256", pin.digest), *lineage.items(),
              ("installed_by", INSTALL_COMMAND)]
    return "".join(f"{key:<19}{value}\n" for key, value in fields)


def kit_stamp_matches(directory: Path, pin: pin_table.Pin, slug: str, table: Pins) -> str | None:
    """Return why the stamp of a kit does not name the pin, or None."""
    fields = stamp_fields(directory / STAMP)
    if fields.get("tag") != pin.version or fields.get("sha256") != pin.digest:
        return (f"the stamp reads tag {fields.get('tag') or '<absent>'} sha256 {fields.get('sha256') or '<absent>'}, "
                f"the pin says tag {pin.version} sha256 {pin.digest}.")
    return None


# The version line of ruff, and the stamp of mold and clang-format.


def check_named_version(name: str, line: str, version: str) -> None:
    """Make sure that the output of `NAME --version` of ruff is the name and the pinned version.

    Raises:
        InstallError: If it names a different program or a different version
    """
    if line != f"{name} {version}":
        raise InstallError(f"the binary reports {line!r}, the pin says {name} {version}.", NOT_PINNED)


def version_stamp(pin: pin_table.Pin, slug: str, table: Pins) -> str:
    """Return the stamp of mold or clang-format, and the first line of the stamp of cmake: the version and the SHA-256."""
    return f"{pin.version} {pin.digest}\n"


def version_stamp_matches(directory: Path, pin: pin_table.Pin, slug: str, table: Pins) -> str | None:
    """Return why the stamp of mold or clang-format does not name the pin, or None."""
    try:
        found = (directory / STAMP).read_text(encoding="utf-8").strip()
    except OSError:
        found = ""
    if found != f"{pin.version} {pin.digest}":
        return f"the stamp reads {found!r}, the pin says '{pin.version} {pin.digest}'."
    return None


# The programs with a line `NAME version VERSION`: cmake, ctest and clang-format.


def check_version_line(name: str, line: str, version: str) -> None:
    """Make sure that the first line of `NAME --version` is `NAME version VERSION`, with the pinned version.

    Raises:
        InstallError: If the line names a different version or a different program
    """
    if line != f"{name} version {version}":
        raise InstallError(f"{name} gives {line!r}, the pin says {name} version {version}.", NOT_PINNED)


def verify_programs(directory: Path, names: tuple[str, ...], version: str) -> None:
    """Make sure that each named program of the bin directory of a directory gives the pinned version line.

    Raises:
        InstallError: If a program is missing, or its version line names a different version
    """
    bin_dir = directory / "bin"
    for name in names:
        program = bin_dir / name
        if not is_executable(program):
            raise InstallError(f"{program} is missing or not executable.", NOT_PINNED)
        status, output = run_program([str(program), "--version"])
        if status != 0:
            raise InstallError(f"{program} --version fails.", NOT_PINNED)
        lines = output.splitlines()
        check_version_line(name, lines[0].strip() if lines else "", version)


def verify_cmake(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that the cmake and the ctest of a directory give the pinned version.

    Raises:
        InstallError: If a program is missing, or its version line names a different version
    """
    verify_programs(directory, ("cmake", "ctest"), pin.version)


def verify_clang_format(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that the clang-format of a directory gives the pinned version.

    Raises:
        InstallError: If the program is missing, or its version line names a different version
    """
    verify_programs(directory, ("clang-format",), pin.version)


# mold.

# The programs of the bin directory of mold.  GCC runs ld.mold, a link to mold, for -fuse-ld=mold.
MOLD_PROGRAMS = ("mold", "ld.mold")


def check_mold_version(line: str, version: str) -> None:
    """Make sure that the first line of `mold --version` names mold and the pinned version.

    mold gives `mold VERSION (COMMIT; compatible with GNU ld)`.

    Raises:
        InstallError: If the line names a different program or a different version
    """
    if not line.startswith(f"mold {version} ("):
        raise InstallError(f"mold gives {line!r}, the pin says mold {version}.", NOT_PINNED)


def verify_mold(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that mold and ld.mold of the bin directory of a directory give the pinned version.

    Raises:
        InstallError: If a program is missing, or its version line names a different version
    """
    for name in MOLD_PROGRAMS:
        program = directory / "bin" / name
        if not is_executable(program):
            raise InstallError(f"{program} is missing or not executable.", NOT_PINNED)
        status, output = run_program([str(program), "--version"])
        if status != 0:
            raise InstallError(f"{program} --version fails.", NOT_PINNED)
        lines = output.splitlines()
        check_mold_version(lines[0].strip() if lines else "", pin.version)


def unpack_wheel(package: str, download_path: Path, staging: Path, pin: pin_table.Pin) -> Path:
    """Unpack the directory PACKAGE/data of a wheel into staging/out, and return staging/out.

    The wheel of clang-format holds its program in clang_format/data/bin.  The
    unpack of a zip file does not give a program its mode bits.  This function
    gives each program of bin its mode bit.

    Raises:
        InstallError: If the wheel holds no directory PACKAGE/data/bin
    """
    import zipfile

    unpacked = staging / "unpacked"
    with zipfile.ZipFile(download_path) as archive:
        archive.extractall(unpacked)
    data = unpacked / package / "data"
    if not (data / "bin").is_dir():
        raise InstallError(f"the wheel {download_path.name} holds no directory {package}/data/bin.", NOT_PINNED)
    out = staging / "out"
    data.rename(out)
    for program in (out / "bin").iterdir():
        program.chmod(program.stat().st_mode | 0o111)
    return out


# The tools of via=pip (the pip tools).

# The pins of the packages of mypy, other than the pin mypy.
MYPY_REQUIRES = ("ast-serialize", "librt", "mypy-extensions", "pathspec", "typing-extensions")


def requirements(pins: tuple[pin_table.Pin, ...]) -> str:
    """Return the text of the file `requirements.txt` of pip: the name, the URL and the SHA-256 of each pin."""
    return "".join(f"{pin.name} @ {pin.source} --hash=sha256:{pin.digest}\n" for pin in pins)


def pip_command(arguments: list[str]) -> list[str]:
    """Return the words that run pip in this Python, in isolated mode, with arguments."""
    return [sys.executable, "-I", "-m", "pip", *arguments]


def pip_install(tool: Tool, pin: pin_table.Pin, table: Pins, staging: Path) -> Path:
    """Install the pins of a tool of via=pip into staging/out/site with pip, and return staging/out (the pip tools).

    Raises:
        InstallError: With the status UNSUPPORTED when this Python has no pip, and NOT_PINNED when pip refuses a pin
    """
    out = staging / "out"
    with tempfile.TemporaryDirectory(prefix="setup-pip-") as scratch:
        listing = Path(scratch) / "requirements.txt"
        listing.write_text(requirements(required_pins(tool.name, tool.requires, pin, table)), encoding="utf-8")
        status, output = run_program(pip_command(["install", *PIP_OPTIONS, "--target", str(out / SITE), "-r",
                                                  str(listing)]), with_errors=True, timeout_s=PIP_TIMEOUT_S)
    if status != 0 and NO_PIP in output:
        raise InstallError(f"the Python {sys.executable} has no pip, which installs {tool.name}.", UNSUPPORTED)
    if status != 0:
        raise InstallError(f"pip refuses the pins of {tool.name}, and nothing was installed:\n{output}", NOT_PINNED)
    return out


def mypy_command(site: Path, arguments: list[str]) -> list[str]:
    """Return the words that start the mypy of a site directory with arguments, with no site of this Python."""
    return [sys.executable, "-I", "-S", "-c", MYPY_START, str(site), *arguments]


def check_mypy_version(line: str, version: str) -> None:
    """Make sure that the output of `mypy --version` names the pinned version and a compiled mypy.

    Raises:
        InstallError: If it names a different version, or a mypy of pure Python
    """
    if line != f"mypy {version} (compiled: yes)":
        raise InstallError(f"mypy reports {line!r}, the pin says mypy {version} (compiled: yes).", NOT_PINNED)


def verify_mypy(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that the site directory of a directory holds the pinned mypy, which starts.

    Raises:
        InstallError: If mypy is missing, does not start or gives a different version
    """
    site = directory / SITE
    if not (site / "mypy").is_dir():
        raise InstallError(f"{site} holds no package mypy.", NOT_PINNED)
    status, output = run_program(mypy_command(site, ["--version"]), with_errors=True)
    if status != 0:
        raise InstallError(f"the mypy of {site} does not start:\n{output}", NOT_PINNED)
    check_mypy_version(output.strip(), pin.version)


def verify_mpmath(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that the site directory of a directory holds the pinned mpmath, which imports.

    Raises:
        InstallError: If mpmath is missing, does not import or gives a different version
    """
    site = directory / SITE
    if not (site / "mpmath" / "__init__.py").is_file():
        raise InstallError(f"{site} holds no package mpmath.", NOT_PINNED)
    start = "import sys; sys.path.insert(0, sys.argv[1]); import mpmath; print(mpmath.__version__)"
    status, output = run_program([sys.executable, "-I", "-S", "-c", start, str(site)], with_errors=True)
    if status != 0:
        raise InstallError(f"the mpmath of {site} does not import:\n{output}", NOT_PINNED)
    if output.strip() != pin.version:
        raise InstallError(f"the mpmath of {site} reports {output.strip()!r}, the pin says {pin.version}.", NOT_PINNED)


def verify_ruff(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that the binary of the site directory of a directory gives the pinned version of ruff.

    Raises:
        InstallError: If the binary is missing, or gives a different version
    """
    binary = directory / SITE / "bin" / "ruff"
    if not is_executable(binary):
        raise InstallError(f"{binary} is missing or not executable.", NOT_PINNED)
    status, output = run_program([str(binary), "--version"], with_errors=True)
    if status != 0:
        raise InstallError(f"{binary} --version fails:\n{output}", NOT_PINNED)
    check_named_version("ruff", output.strip(), pin.version)


def pip_unpack(download_path: Path, staging: Path, pin: pin_table.Pin) -> Path:
    """Refuse the call: pip_install() installs a tool of via=pip, and no download comes before it.

    Raises:
        InstallError: Always
    """
    raise InstallError(f"the pin {pin.name} has via=pip, and pip installs it with no unpack.", NOT_PINNED)


def pip_stamp(requires: tuple[str, ...], pin: pin_table.Pin, slug: str, table: Pins) -> str:
    """Return the stamp of a tool of via=pip: the name, the version and the SHA-256 of each of its pins."""
    return "".join(f"{item.name} {item.version} {item.digest}\n"
                   for item in required_pins(pin.name, requires, pin, table))


def pip_stamp_matches(requires: tuple[str, ...], directory: Path, pin: pin_table.Pin, slug: str,
                      table: Pins) -> str | None:
    """Return why the stamp of a tool of via=pip does not name each of its pins, or None."""
    try:
        found = (directory / STAMP).read_text(encoding="utf-8")
    except OSError:
        found = ""
    wanted = pip_stamp(requires, pin, slug, table)
    if found != wanted:
        return f"the stamp reads {found!r}, the pins say {wanted!r}."
    return None


# The sources of the bench (the sources of the bench).

# The files that the source of each tool must hold: the headers that the bench includes and the license.
SOURCE_FILES = {
    "fluxsort": ("src/fluxsort.h", "src/fluxsort.c", "src/quadsort.h", "src/quadsort.c", "LICENSE"),
    "x86-simd-sort": ("src/x86simdsort-static-incl.h", "src/xss-common-qsort.h", "src/avx2-32bit-qsort.hpp",
                      "src/avx512-32bit-qsort.hpp", "LICENSE.md"),
    "rapidhash": ("rapidhash.h", "LICENSE"),
    "rigtorp-spscqueue": ("include/rigtorp/SPSCQueue.h", "LICENSE"),
    "rigtorp-mpmcqueue": ("include/rigtorp/MPMCQueue.h", "LICENSE"),
    "moodycamel-concurrentqueue": ("concurrentqueue.h", "LICENSE.md"),
    "blake3": ("c/blake3.h", "c/blake3_impl.h", "c/blake3.c", "c/blake3_dispatch.c", "c/blake3_portable.c",
               "c/blake3_sse2_x86-64_unix.S", "c/blake3_sse41_x86-64_unix.S", "c/blake3_avx2_x86-64_unix.S",
               "c/blake3_avx512_x86-64_unix.S", "c/blake3_neon.c", "LICENSE_CC0"),
    "jemalloc": ("configure", "Makefile.in", "VERSION", "include/jemalloc/jemalloc_macros.h.in", "COPYING"),
    "mimalloc": ("src/static.c", "include/mimalloc.h", "LICENSE"),
    "snmalloc": ("src/snmalloc/override/malloc.cc", "src/snmalloc/snmalloc.h", "LICENSE"),
    "core-math": ("src/binary32/exp/expf.c", "src/binary32/log/logf.c", "src/binary32/erf/erff.c",
                  "src/binary64/exp/exp.c", "src/binary64/log/log.c", "src/binary64/erf/erf.c", "LICENSE"),
    "gmp": ("configure", "gmp-h.in", "COPYING.LESSERv3"),
    "mpfr": ("configure", "src/mpfr.h", "COPYING.LESSER"),
    "sleef": ("CMakeLists.txt", "src/libm/sleefdp.c", "LICENSE.txt"),
}


def unpack_source(download_path: Path, staging: Path, pin: pin_table.Pin) -> Path:
    """Unpack the archive of a source into staging/unpacked, and return its one top directory.

    The archive of a commit of GitHub holds one top directory, the name of the
    repository and the commit.  The archive of a release holds one top
    directory, the name and the version.  The archive is a tarball of gzip or
    of bzip2, and tarfile reads the compression from the first bytes.

    Raises:
        InstallError: If the archive holds a file at its top, or more than one top directory
    """
    import tarfile

    unpacked = staging / "unpacked"
    with tarfile.open(download_path, "r:*") as archive:
        archive.extractall(unpacked, filter="data")
    tops = sorted(unpacked.iterdir())
    if len(tops) != 1 or not tops[0].is_dir():
        raise InstallError(f"the archive {download_path.name} does not unpack to one top directory.", NOT_PINNED)
    return tops[0]


def verify_source(files: tuple[str, ...], directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that the directory of a source holds each named file: the headers of the bench and the license.

    Raises:
        InstallError: If a file is missing
    """
    missing = [name for name in files if not (directory / name).is_file()]
    if missing:
        raise InstallError(f"{directory} holds no {', '.join(missing)}.", NOT_PINNED)


# The Sail compiler.

# The files of the release that `setup sail-x86` reads.
SAIL_FILES = ("bin/z3", "share/sail/lib/prelude.sail", "share/sail/lib/sail.h", "LICENSE", "THIRD_PARTY_FILES.md")


def verify_sail(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that a directory holds the files of SAIL_FILES, and that its Sail compiler gives the pinned version.

    The compiler gives `Sail VERSION (BRANCH @ COMMIT)`.

    Raises:
        InstallError: If a file is missing, or the compiler gives a different version
    """
    verify_source(SAIL_FILES, directory, pin, table)
    program = directory / "bin" / "sail"
    if not is_executable(program):
        raise InstallError(f"{program} is missing or not executable.", NOT_PINNED)
    status, output = run_program([str(program), "--version"])
    if status != 0 or not output.startswith(f"Sail {pin.version} ("):
        raise InstallError(f"{program} gives {output.strip()!r}, the pin says Sail {pin.version}.", NOT_PINNED)


# The built tools.

# The bytes of the end of the output of a step of a build that an error gives.
BUILD_OUTPUT_TAIL = 4000


def run_build_step(words: list[str], environment: dict[str, str], timeout_s: float, cwd: Path | None = None) -> None:
    """Run one step of the build of a tool.

    Raises:
        InstallError: With the status UNSUPPORTED when the step cannot start, and NOT_PINNED when it fails
    """
    status, output = run_program(words, environment, with_errors=True, timeout_s=timeout_s, cwd=cwd)
    if status == 127:
        raise InstallError(f"`{' '.join(words)}` cannot start: {output}", UNSUPPORTED)
    if status != 0:
        raise InstallError(f"`{' '.join(words)}` fails, and nothing was installed:\n{output[-BUILD_OUTPUT_TAIL:]}",
                           NOT_PINNED)


def built_stamp_problem(directory: Path, wanted: str, names: str) -> str | None:
    """Return why the stamp of the directory of a built tool is not the wanted text, or None.

    `names` tells what gives the wanted text, for the message.
    """
    try:
        found = (directory / STAMP).read_text(encoding="utf-8")
    except OSError:
        found = ""
    return None if found == wanted else f"the stamp of {directory} reads {found!r}, {names} say {wanted!r}."


# CMake.

# The patches of CMake, which the install applies in name sequence.  The head of each one gives its cause.
CMAKE_PATCHES = REPO_ROOT / "utils" / "toolchain" / "cmake" / "patches"
# The words of the configure of CMake.  No command of the tree downloads through cmake or ctest, so the build needs no
# OpenSSL.  Its own curl takes libidn2 when the host has the development files, so one name of a directory would stand
# for two programs.
CMAKE_WORDS = ("-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_USE_OPENSSL=OFF", "-DCMAKE_DISABLE_FIND_PACKAGE_Libidn2=ON",
               "-DBUILD_TESTING=OFF", "-DBUILD_CursesDialog=OFF", "-DBUILD_QtDialog=OFF")
# The variables of the caller that would change the flags or the destination of the build.
CMAKE_BUILD_VARIABLES = ("CFLAGS", "CXXFLAGS", "CPPFLAGS", "LDFLAGS", "DESTDIR")
# The time limit of one step of the build, which takes approximately 40 minutes of one CPU.
CMAKE_BUILD_TIMEOUT_S = proc.BUILD_S


def cmake_patches() -> list[Path]:
    """Return the patches of CMAKE_PATCHES in name sequence."""
    return sorted(CMAKE_PATCHES.glob("*.patch"))


def cmake_identity() -> str:
    """Return the lines that name a build of CMake: each patch with its SHA-256, then the words of the configure.

    crucible_cmake_build_problem() of cmake/CMakePin.cmake reads the lines of the patches in the stamp.
    Complexity: linear in the size of the patches.
    """
    lines = [f"patch {patch.name} {sha256_of(patch)}\n" for patch in cmake_patches()]
    return "".join([*lines, f"configure {' '.join(CMAKE_WORDS)}\n"])


def apply_cmake_patches(source: Path) -> None:
    """Apply each patch of CMake to an unpacked source.

    git apply skips each file in silence when a repository holds the source and the patch names no file of its top.
    So the source is a repository of its own during the step.

    Raises:
        InstallError: If a patch does not apply
    """
    try:
        git.init(source)
        for patch in cmake_patches():
            print(f"setup install cmake: apply {patch.name}", file=sys.stderr)
            git.run(source, "apply", str(patch), extra={"LC_ALL": "C"})
    except (git.GitError, git.NotIsolated) as error:
        raise InstallError(f"a patch of CMake does not apply, and nothing was installed: {error}", NOT_PINNED) from None
    shutil.rmtree(source / ".git")


def cmake_build(download_path: Path, staging: Path, pin: pin_table.Pin) -> Path:
    """Unpack the source of CMake, patch it, build it, install it into staging/out, and return staging/out.

    The built tools give the steps.  ninja gets no -j, so it obeys the jobserver of `loop heavy`.
    Complexity: one build of CMake.

    Raises:
        InstallError: With the status UNSUPPORTED when a step cannot start, and NOT_PINNED when a patch or a step fails
    """
    top = unpack_source(download_path, staging, pin)
    apply_cmake_patches(top)
    objects, out = staging / "build", staging / "out"
    objects.mkdir()
    environment = {name: value for name, value in proc.environment().items() if name not in CMAKE_BUILD_VARIABLES}
    steps = ([str(top / "bootstrap"), "--generator=Ninja", f"--prefix={out}", "--", *CMAKE_WORDS], ["ninja"],
             ["ninja", "install"])
    for words in steps:
        print(f"setup install cmake: {' '.join(words)}", file=sys.stderr)
        run_build_step(words, environment, CMAKE_BUILD_TIMEOUT_S, objects)
    return out


def cmake_stamp(pin: pin_table.Pin, slug: str, table: Pins) -> str:
    """Return the stamp of CMake: the version and the SHA-256 of the source, and the lines of cmake_identity()."""
    return version_stamp(pin, slug, table) + cmake_identity()


def cmake_stamp_matches(directory: Path, pin: pin_table.Pin, slug: str, table: Pins) -> str | None:
    """Return why the stamp of CMake does not name the pin, each patch and the words of the configure, or None."""
    return built_stamp_problem(directory, cmake_stamp(pin, slug, table), "the pin and the patches")


# AFL++.

# The programs of the AFL++ install that `loop fuzz` runs, and the plugin of the GCC mode.
AFL_PROGRAMS = ("afl-fuzz", "afl-cmin", "afl-showmap", "afl-gcc-fast", "afl-g++-fast")
AFL_PLUGIN = Path("lib/afl/afl-gcc-pass.so")
# The words of make for each step of the build: no Python mode, no Nyx mode, no LLVM mode, and an install root with no
# prefix, so `make install` with DESTDIR puts bin and lib/afl at the top of the staging output.
AFL_MAKE_WORDS = ("NO_PYTHON=1", "NO_NYX=1", "LLVM_CONFIG=/nonexistent", "PREFIX=")
# The time limit of one step of the build.
AFL_BUILD_TIMEOUT_S = proc.TOOL_S
# The unit that afl-g++-fast compiles in the check of an install.
AFL_PROBE = "int main() { return 0; }\n"


def afl_environment() -> dict[str, str]:
    """Return the environment of this process, with the patched GCC as the compilers of the AFL++ tools.

    Each variable of the process whose name starts with AFL_ goes, so an AFL_PATH of the shell, such as one that names
    the plugin of an AFL++ of ~/.local, does not reach the build or the check.  afl-cc then finds the plugin in
    ../lib/afl beside its own program (the built tools).
    """
    c_compiler, cxx_compiler = patched_gcc.toolchain_compilers()
    inherited = {name: value for name, value in proc.environment().items() if not name.startswith("AFL_")}
    return dict(inherited, AFL_CC=str(c_compiler), AFL_CXX=str(cxx_compiler), AFL_QUIET="1")


def compiler_identity() -> str:
    """Return the output of `g++-16p -v` of the patched GCC of the toolchain file, which names that GCC.

    The built tool gives its use.

    Raises:
        InstallError: With the status UNSUPPORTED when the compiler is absent or `-v` fails
    """
    _, cxx_compiler = patched_gcc.toolchain_compilers()
    if not is_executable(cxx_compiler):
        raise InstallError(f"the patched g++ {cxx_compiler} of the toolchain file is absent, and AFL++ builds with it.  "
                           f"Build it with `python3 utils/bin/setup gcc PREFIX`, or set CRUCIBLE_CXX.", UNSUPPORTED)
    status, output = run_program([str(cxx_compiler), "-v"], with_errors=True)
    if status != 0:
        raise InstallError(f"{cxx_compiler} -v fails:\n{output}", UNSUPPORTED)
    return output


def afl_build(download_path: Path, staging: Path, pin: pin_table.Pin) -> Path:
    """Unpack the source of AFL++, build it with the patched GCC, install it into staging/out, and return staging/out.

    The built tool gives the steps.  Complexity: one build of AFL++.

    Raises:
        InstallError: With the status UNSUPPORTED when make cannot start, and NOT_PINNED when a step fails
    """
    top = unpack_source(download_path, staging, pin)
    c_compiler, cxx_compiler = patched_gcc.toolchain_compilers()
    compilers = (f"CC={c_compiler}", f"CXX={cxx_compiler}")
    out = staging / "out"
    steps = (["make", "-C", str(top), f"-j{proc.DEFAULT_JOBS}", "all"], ["make", "-C", str(top), "install",
                                                                         f"DESTDIR={out}"])
    for words in steps:
        run_build_step([*words, *compilers, *AFL_MAKE_WORDS], afl_environment(), AFL_BUILD_TIMEOUT_S)
    return out


def verify_afl(directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that a directory holds the AFL++ of the pin, whose afl-g++-fast compiles with the patched GCC.

    Raises:
        InstallError: If a program or the plugin is missing, afl-fuzz gives a different version, or the probe unit
            does not compile
    """
    missing = [name for name in AFL_PROGRAMS if not is_executable(directory / "bin" / name)]
    if missing or not (directory / AFL_PLUGIN).is_file():
        raise InstallError(f"{directory} holds no {', '.join([*missing, str(AFL_PLUGIN)])}.", NOT_PINNED)
    _, output = run_program([str(directory / "bin" / "afl-fuzz"), "-h"], with_errors=True)
    if f"afl-fuzz++{pin.version}" not in output:
        raise InstallError(f"{directory}/bin/afl-fuzz names no version {pin.version}:\n{output[:400]}", NOT_PINNED)
    with tempfile.TemporaryDirectory(prefix="setup-afl-") as scratch:
        probe = Path(scratch) / "probe.cpp"
        probe.write_text(AFL_PROBE, encoding="utf-8")
        command = [str(directory / "bin" / "afl-g++-fast"), str(probe), "-o", str(Path(scratch) / "probe")]
        status, output = run_program(command, afl_environment(), with_errors=True)
    if status != 0:
        raise InstallError(f"the afl-g++-fast of {directory} does not compile a probe with the patched GCC:\n{output}",
                           NOT_PINNED)


def afl_stamp(pin: pin_table.Pin, slug: str, table: Pins) -> str:
    """Return the stamp of AFL++: the version, the SHA-256 of the pin and the SHA-256 of the identity of the GCC.

    Raises:
        InstallError: If the patched GCC is absent (compiler_identity())
    """
    return f"{pin.version} {pin.digest}\n{hashlib.sha256(compiler_identity().encode()).hexdigest()}\n"


def afl_stamp_matches(directory: Path, pin: pin_table.Pin, slug: str, table: Pins) -> str | None:
    """Return why the stamp of AFL++ does not name the pin and the patched GCC of this time, or None.

    Raises:
        InstallError: If the patched GCC is absent (compiler_identity())
    """
    return built_stamp_problem(directory, afl_stamp(pin, slug, table), "the pin and the patched GCC")


TOOLS: dict[str, Tool] = {
    "tree-sitter": Tool(
        "tree-sitter", "tree-sitter-kit", "tree-sitter-cpp-fork-",
        {"linux-x86_64": "linux-x64", "linux-aarch64": "linux-arm64", "darwin-aarch64": "macos-arm64"},
        verify_kit, unpack_tarball, kit_stamp, kit_stamp_matches, lambda directory: directory / "bin" / "tree-sitter",
        True),
    "cmake": Tool(
        "cmake", "cmake", "cmake-", {"": "build"}, verify_cmake, cmake_build, cmake_stamp, cmake_stamp_matches,
        lambda directory: directory / "bin", True, identity=cmake_identity),
    "mold": Tool(
        "mold", "mold", "mold-", {"linux-x86_64": "x86_64", "linux-aarch64": "aarch64"},
        verify_mold, unpack_tarball, version_stamp, version_stamp_matches, lambda directory: directory / "bin", False),
    "mypy": Tool(
        "mypy", "mypy", "mypy-", {"linux-x86_64": "x86_64", "linux-aarch64": "aarch64"},
        verify_mypy, pip_unpack, functools.partial(pip_stamp, MYPY_REQUIRES),
        functools.partial(pip_stamp_matches, MYPY_REQUIRES), lambda directory: directory / SITE, False, MYPY_REQUIRES),
    "ruff": Tool(
        "ruff", "ruff", "ruff-", {"linux-x86_64": "x86_64", "linux-aarch64": "aarch64"},
        verify_ruff, pip_unpack, functools.partial(pip_stamp, ()), functools.partial(pip_stamp_matches, ()),
        lambda directory: directory / SITE / "bin" / "ruff", False),
    "clang-format": Tool(
        "clang-format", "clang-format", "clang-format-",
        {"linux-x86_64": "x86_64", "linux-aarch64": "aarch64", "darwin-aarch64": "macos-arm64"},
        verify_clang_format, functools.partial(unpack_wheel, "clang_format"), version_stamp, version_stamp_matches,
        lambda directory: directory / "bin" / "clang-format", False),
    "fluxsort": Tool(
        "fluxsort", "fluxsort", "fluxsort-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["fluxsort"]),
        unpack_source, version_stamp, version_stamp_matches, lambda directory: directory / "src", False),
    "x86-simd-sort": Tool(
        "x86-simd-sort", "x86-simd-sort", "x86-simd-sort-", {"": "source"},
        functools.partial(verify_source, SOURCE_FILES["x86-simd-sort"]), unpack_source, version_stamp,
        version_stamp_matches, lambda directory: directory / "src", False),
    "rapidhash": Tool(
        "rapidhash", "rapidhash", "rapidhash-", {"": "source"},
        functools.partial(verify_source, SOURCE_FILES["rapidhash"]), unpack_source, version_stamp,
        version_stamp_matches, lambda directory: directory, False),
    "rigtorp-spscqueue": Tool(
        "rigtorp-spscqueue", "rigtorp-spscqueue", "rigtorp-spscqueue-", {"": "source"},
        functools.partial(verify_source, SOURCE_FILES["rigtorp-spscqueue"]), unpack_source, version_stamp,
        version_stamp_matches, lambda directory: directory / "include", False),
    "rigtorp-mpmcqueue": Tool(
        "rigtorp-mpmcqueue", "rigtorp-mpmcqueue", "rigtorp-mpmcqueue-", {"": "source"},
        functools.partial(verify_source, SOURCE_FILES["rigtorp-mpmcqueue"]), unpack_source, version_stamp,
        version_stamp_matches, lambda directory: directory / "include", False),
    "moodycamel-concurrentqueue": Tool(
        "moodycamel-concurrentqueue", "moodycamel-concurrentqueue", "moodycamel-concurrentqueue-", {"": "source"},
        functools.partial(verify_source, SOURCE_FILES["moodycamel-concurrentqueue"]), unpack_source, version_stamp,
        version_stamp_matches, lambda directory: directory, False),
    "blake3": Tool(
        "blake3", "blake3", "blake3-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["blake3"]),
        unpack_source, version_stamp, version_stamp_matches, lambda directory: directory / "c", False),
    "jemalloc": Tool(
        "jemalloc", "jemalloc", "jemalloc-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["jemalloc"]),
        unpack_source, version_stamp, version_stamp_matches, lambda directory: directory, False),
    "mimalloc": Tool(
        "mimalloc", "mimalloc", "mimalloc-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["mimalloc"]),
        unpack_source, version_stamp, version_stamp_matches, lambda directory: directory, False),
    "snmalloc": Tool(
        "snmalloc", "snmalloc", "snmalloc-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["snmalloc"]),
        unpack_source, version_stamp, version_stamp_matches, lambda directory: directory / "src", False),
    "core-math": Tool(
        "core-math", "core-math", "core-math-", {"": "source"},
        functools.partial(verify_source, SOURCE_FILES["core-math"]), unpack_source, version_stamp,
        version_stamp_matches, lambda directory: directory, False),
    "gmp": Tool(
        "gmp", "gmp", "gmp-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["gmp"]), unpack_source,
        version_stamp, version_stamp_matches, lambda directory: directory, False),
    "mpfr": Tool(
        "mpfr", "mpfr", "mpfr-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["mpfr"]),
        unpack_source, version_stamp, version_stamp_matches, lambda directory: directory, False),
    "sleef": Tool(
        "sleef", "sleef", "sleef-", {"": "source"}, functools.partial(verify_source, SOURCE_FILES["sleef"]),
        unpack_source, version_stamp, version_stamp_matches, lambda directory: directory, False),
    "mpmath": Tool(
        "mpmath", "mpmath", "mpmath-", {"": "any"}, verify_mpmath, pip_unpack, functools.partial(pip_stamp, ()),
        functools.partial(pip_stamp_matches, ()), lambda directory: directory / SITE, False),
    "sail": Tool(
        "sail", "sail", "sail-", {"linux-x86_64": "x86_64"}, verify_sail, unpack_source, version_stamp,
        version_stamp_matches, lambda directory: directory / "bin", False),
    "aflplusplus": Tool(
        "aflplusplus", "aflplusplus", "aflplusplus-", {"": "build"}, verify_afl, afl_build, afl_stamp,
        afl_stamp_matches, lambda directory: directory / "bin", False, identity=compiler_identity),
}


# ── Verify, install and find ───────────────────────────────────────


def verify_installed(tool: Tool, directory: Path, pin: pin_table.Pin, table: Pins) -> None:
    """Make sure that an installed directory meets its pin: the stamp, then the checks of the tool.

    Raises:
        InstallError: With the status ABSENT when the directory is absent, else NOT_PINNED
    """
    if not directory.is_dir():
        raise InstallError(f"the {tool.name} of the pin is absent from {directory}.", ABSENT)
    if not (directory / STAMP).is_file():
        raise InstallError(f"{directory} has no {STAMP} stamp.  The install did not complete.", NOT_PINNED)
    problem = tool.stamp_matches(directory, pin, tool.slug(pin), table)
    if problem is not None:
        raise InstallError(problem, NOT_PINNED)
    tool.verify(directory, pin, table)


def installed(name: str, root: Path | None = None, table: Pins | None = None) -> Path:
    """Return the directory of an installed tool that meets its pin, and record its use.

    Args:
        name: A tool of TOOLS
        root: The tools directory, by default tools_root() of assay.core.cache
        table: The pins, by default the pin table of the tree

    Raises:
        InstallError: If the tool is absent or does not meet its pin, with the status ABSENT, or UNSUPPORTED when the
            host has no pin
    """
    tool = TOOLS[name]
    pins = pin_table.load() if table is None else table
    pin = pin_of(tool, pins)
    directory = directory_of(tool, pin, cache.tools_root() if root is None else root, pins)
    try:
        verify_installed(tool, directory, pin, pins)
    except InstallError as error:
        raise InstallError(f"the pinned {name} is not installed: {error}  Run: {INSTALL_COMMAND} {name}",
                           ABSENT) from None
    mark_used(directory)
    return directory


def program(name: str, root: Path | None = None, table: Pins | None = None) -> Path:
    """Return what --print-bin prints for an installed tool (the tools), and record its use.

    Raises:
        InstallError: As installed() does
    """
    return TOOLS[name].program(installed(name, root, table))


def program_problem(name: str, path: Path, table: Pins | None = None) -> str | None:
    """Return why a program of a bin directory is not of an install of a tool at its pin, or None.

    The stamp beside the bin directory decides, with each symlink of the path resolved, and the program does not run.
    The check holds for a directory outside the tools directory too.  It records the use of an install at the pin.

    Args:
        name: A tool of TOOLS
        path: The program, which can be a symlink, or the exe link of a process
        table: The pins, by default the pin table of the tree

    Raises:
        InstallError: If the table has no pin of the tool for this host
    """
    tool = TOOLS[name]
    pins = pin_table.load() if table is None else table
    pin = pin_of(tool, pins)
    directory = path.resolve().parent.parent
    problem = tool.stamp_matches(directory, pin, tool.slug(pin), pins)
    if problem is None:
        mark_used(directory)
    return problem


def finish(tool: Tool, directory: Path, root: Path) -> None:
    """Record the use of a tool, remove each directory of the tool that no run used for long, and export its bin."""
    mark_used(directory)
    prune(root, tool.prefix, directory)
    if tool.exports_bin:
        export_github_path(directory / "bin", tool.name)


def fetched(tool: Tool, pin: pin_table.Pin, staging: Path, fetch: Callable[[str, Path], None]) -> Path:
    """Download a pin into the staging directory, check its SHA-256, and return what `tool.unpack` gives.

    Raises:
        InstallError: If the download fails, or its SHA-256 is not the digest of the pin
    """
    download_path = staging / PurePosixPath(urllib.parse.urlsplit(pin.source).path).name
    print(f"setup install {tool.name}: download {pin.source}", file=sys.stderr)
    fetch(pin.source, download_path)
    got = sha256_of(download_path)
    if got != pin.digest:
        raise InstallError(f"SHA256 mismatch for {download_path.name}.\n  got  {got}\n  want {pin.digest}\n"
                           f"Nothing was installed.", NOT_PINNED)
    print(f"setup install {tool.name}: SHA256 matches the pin.", file=sys.stderr)
    return tool.unpack(download_path, staging, pin)


def install(name: str, root: Path | None = None, fetch: Callable[[str, Path], None] = download,
            table: Pins | None = None) -> Path:
    """Install one tool when it is absent or off its pin, and return its directory.

    Args:
        name: A tool of TOOLS
        root: The tools directory, by default tools_root() of assay.core.cache
        fetch: The function that downloads a URL into a file.  A test gives a function that copies a planted file
        table: The pins, by default the pin table of the tree

    Raises:
        InstallError: If the download, its SHA-256 or a check of the unpacked tool fails
    """
    tool = TOOLS[name]
    pins = pin_table.load() if table is None else table
    pin = pin_of(tool, pins)
    base = cache.tools_root() if root is None else root
    directory = directory_of(tool, pin, base, pins)
    try:
        verify_installed(tool, directory, pin, pins)
    except InstallError:
        pass
    else:
        print(f"setup install {name}: already at the pin ({pin.version}, {pin.platform}) at {directory}.",
              file=sys.stderr)
        finish(tool, directory, base)
        return directory
    base.mkdir(parents=True, exist_ok=True)
    # The staging directory is under the tools directory, so the final rename stays on one file system.
    staging = Path(tempfile.mkdtemp(prefix=STAGING_PREFIX, dir=base))
    try:
        if pin.via == pin_table.Via.PIP:
            print(f"setup install {name}: pip installs the pins of {name} with their SHA-256", file=sys.stderr)
            unpacked = pip_install(tool, pin, pins, staging)
        else:
            unpacked = fetched(tool, pin, staging, fetch)
        tool.verify(unpacked, pin, pins)
        (unpacked / STAMP).write_text(tool.stamp(pin, tool.slug(pin), pins), encoding="utf-8")
        # A directory at the final path failed the check above, so it is damaged or incomplete.
        if directory.exists():
            retire(directory, base)
        if publish(unpacked, directory):
            print(f"setup install {name}: installed {pin.version} at {directory}", file=sys.stderr)
        else:
            try:
                verify_installed(tool, directory, pin, pins)
            except InstallError:
                raise InstallError(f"the verified {name} did not move to {directory}.  Nothing was installed.",
                                   NOT_PINNED) from None
            print(f"setup install {name}: another install put the tool at {directory} first.", file=sys.stderr)
    finally:
        shutil.rmtree(staging, ignore_errors=True)
    finish(tool, directory, base)
    return directory


# ── The command ────────────────────────────────────────────────────

# Each name that `setup install` accepts: the tools of TOOLS, and the toolchain of the oracle.
NAMES = (*TOOLS, "oracle", MERGE_DRIVER)


def install_merge_driver() -> None:
    """Write the configuration of the merge driver of git into the shared configuration (assay.setup.merge_driver).

    Raises:
        InstallError: If git cannot read or write the configuration
    """
    from assay.setup import merge_driver

    try:
        lines = merge_driver.configure(REPO_ROOT)
    except git.GitError as error:
        raise InstallError(f"the configuration of the merge driver cannot be written: {error}", NOT_PINNED) from None
    for line in lines:
        print(f"setup install {MERGE_DRIVER}: {line}", file=sys.stderr)


def install_oracle() -> None:
    """Install the toolchain of the crash-stop oracle into the cache of the oracle (assay.setup.oracle)."""
    from assay.oracle.rocq import OracleError
    from assay.setup import oracle

    try:
        root = oracle.install()
    except OracleError as error:
        raise InstallError(f"the toolchain of the oracle does not install: {error}", NOT_PINNED) from None
    print(f"setup install oracle: the toolchain is in {root}", file=sys.stderr)


def main(argv: list[str]) -> int:
    """Install the named tools, or print the program or the directory of one tool.

    Args:
        argv: The words after `setup install`

    Returns:
        The exit status (the docstring of the module)
    """
    from assay.core import cli

    parser = cli.parser("setup install", "install each pinned tool, or print the program of an installed tool")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--print-bin", metavar="TOOL", choices=tuple(TOOLS), help="print the program of a tool")
    mode.add_argument("--print-dir", metavar="TOOL", choices=tuple(TOOLS),
                      help="print the install directory of a tool, also when it is absent")
    parser.add_argument("tools", nargs="*", metavar="TOOL", help=f"one of {', '.join(NAMES)}")
    options = parser.parse_args(argv)
    unknown = [name for name in options.tools if name not in NAMES]
    if unknown:
        parser.error(f"{', '.join(unknown)} is not a tool.  The tools are {', '.join(NAMES)}")
    try:
        if options.print_dir:
            tool = TOOLS[options.print_dir]
            pins = pin_table.load()
            print(directory_of(tool, pin_of(tool, pins), cache.tools_root(), pins))
            return OK
        if options.print_bin:
            print(program(options.print_bin))
            return OK
        for name in options.tools or DEFAULT_TOOLS:
            if name == "oracle":
                install_oracle()
            elif name == MERGE_DRIVER:
                install_merge_driver()
            else:
                install(name)
    except InstallError as error:
        print(f"setup install: {error}", file=sys.stderr)
        return error.status
    return OK
