"""setup sail-x86 — build and install the library of sail-x86, the formal model of x86-64 that the order check steps.

usage:
    setup sail-x86 [PREFIX] [JOBS] [--work DIR]  build the library and install it into PREFIX (the prefix)
    setup sail-x86 --print-prefix                print the prefix of an install that meets the pins.  No network

Model
    sail-x86 is a model of x86-64 in the language Sail.  The Sail compiler
    makes one C++ class of it, x86::Model, and the class calls an extern
    member function for each float operation and each memory access.  The test
    of the order of the kernels (test/order_proof/) gives its own definitions
    of these functions.  Only that test uses the library, and the product
    links none of it.  A build of the preset default needs the install, and
    the configure step refuses with the command of this module when it is
    missing (cmake/SailX86.cmake).

Pins
    The pin sail-x86 of utils/pins.txt gives the commit of the model.  The pin
    sail gives the release of the Sail compiler with its own z3, and the pin
    gmp gives the source of the integer library of the runtime of Sail.
    `setup install` downloads the last two and checks their SHA-256.  Nobody
    needs a Sail or a GMP of the host.

Build
    1. Download the commit of the model, and generate its C++ code with the
       pinned Sail.  The type checker of Sail asks z3 approximately 45000
       questions, so this step takes approximately 35 minutes on one CPU.
    2. Build the static library of GMP from its C code.
    3. Compile the model, the runtime of Sail and the extern functions of the
       user-mode emulator with the patched GCC.
    4. Make each symbol of the extern functions weak.  A program that defines
       some of them then gets its own definitions, and the rest of the
       library.
    5. Merge the objects into one.
    6. Link a probe program, and step one instruction with it.
    With --work, the trees and the answers of z3 stay in DIR, and a second run
    continues there.

Install
    PREFIX/lib      libsail_x86.a, one object with the model, the runtime of
                    Sail and the functions of GMP that they call
    PREFIX/include  the headers of the model, of the runtime of Sail and of GMP
    PREFIX/share/licenses
                    the MIT license of sail-x86, the BSD license of Sail, and
                    the licenses of GMP
    PREFIX/manifest.txt
                    the pins of the build, the recipe, and the SHA-256 of each
                    installed file
    The install goes into a staging directory beside PREFIX, and one rename
    moves it into place.  An install of this module at PREFIX is replaced, and
    a directory with other contents stays and stops the command.

Prefix
    CRUCIBLE_SAIL_X86_PREFIX names the prefix that a build of the tree reads,
    and a command with no PREFIX installs there.  If the variable is not set,
    the prefix is ~/.local/sail-x86-COMMIT, with the first 7 digits of the
    commit of the pin, so two pins never share a prefix.  --print-prefix reads
    the manifest, compares its pins and its recipe, and takes the SHA-256 of
    each file.

Exit status: 0 on success, 1 when a step or a check fails, 2 on a usage error.

`guard selftest tests.setup.test_sail_x86` does a test of the module.
"""

import os
import shutil
import tempfile
from collections.abc import Mapping
from dataclasses import dataclass
from pathlib import Path

from assay.core import pins as pin_table
from assay.core import proc
from assay.core import report as check_report
from assay.setup import gcc as patched_gcc

PIN_NAME = "sail-x86"
# The tools of assay.setup.install that the build reads.
SAIL_TOOL = "sail"
GMP_TOOL = "gmp"
PREFIX_VARIABLE = "CRUCIBLE_SAIL_X86_PREFIX"
COMMAND = "python3 utils/bin/setup sail-x86"
MANIFEST = "manifest.txt"
# The version of the steps of the build.  A change of a step that changes the library gives it a new value, and each
# install of an earlier recipe then fails its check.
RECIPE = "1"
# The programs of the host that the build runs.
TOOLS = ("git", "tar", "make", "m4", "ar", "objcopy")
# The words of the Sail compiler, as the CMake build of sail-x86 gives them, without the paths.
SAIL_WORDS = (
    "--require-version",
    "0.20",
    "-O",
    "--Oconstant-fold",
    "--memo-z3",
    "--cpp",
    "--cpp-namespace",
    "x86",
    "--cpp-derive-from",
    "public X86PlatformBase",
    "--c-no-main",
    "--c-header-include",
    "x86-platform-base.h",
    "--c-include",
    "x86-platform-impl.h",
    "--c-preserve",
    "step",
    "--c-preserve",
    "run",
    "--c-preserve",
    "enable_features_v1",
    "--c-preserve",
    "enable_features_v2",
    "--c-preserve",
    "enable_features_v3",
    "--c-preserve",
    "enable_features_v4",
    "--c-preserve",
    "enable_features_all",
    "--all-modules",
)
# The code words of each object.  A program of the tree has the marks of control-flow protection, and the link keeps
# them only when each object has them.
OBJECT_WORDS = ("-O2", "-fPIC", "-fcf-protection=full")
# The functions of GMP that a program calls beside the model, for the merge of the objects.
GMP_CALLS = ("__gmpz_import", "__gmpz_limbs_read", "__gmpz_get_ui", "__gmpz_size")
# The instruction sets that the extern functions of the emulator name.  The model picks them by a branch at run time.
MODEL_ISA = ("-maes", "-mpclmul", "-msha", "-mgfni", "-msse4.2", "-mrdrnd", "-mrdseed")
RUNTIME_UNITS = ("rts", "sail", "sail_failure", "elf")
EXTERN_UNITS = ("usermode-emu/x86-externals.cpp", "emu-shared/x86-externals-common.cpp")
SAIL_HEADERS = ("rts.h", "sail.h", "sail_config.h", "sail_failure.h", "elf.h", "cJSON.h")
# The program that proves an install: it links the library, and it steps one `xor eax, eax` in long mode.
PROBE = """#include "sail_x86_model.h"
#include "x86-helpers.h"
#include <cstdio>
#include <memory>
int main() {
    static unsigned char const code[] = {0x31, 0xC0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
                                         0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    auto model = std::make_unique<x86::Model>();
    model->model_init();
    model->zinitializze_registers(UNIT);
    model->zx87_init(UNIT);
    model->zenable_features_v3(UNIT);
    model->zcur_mode = x86::zLongMode;
    model->zcur_cpl = 3;
    model->zSegCache.data[x86::SEG_CS].zseg_l = 1;
    model->zEFER = 0xD01;
    model->zRIP = __builtin_bit_cast(unsigned long, &code[0]);
    unsigned long const before = model->zRIP;
    model->zstep(UNIT);
    std::printf("%lu\\n", model->zfault_pending ? 0 : static_cast<unsigned long>(model->zRIP) - before);
    return 0;
}
"""


class ModelError(Exception):
    """A check of the host, a step of the build or a check of an install fails."""


@dataclass(frozen=True, slots=True)
class Pins:
    """The three pins of the library: the commit of the model, the Sail compiler and GMP."""

    model: pin_table.Pin
    sail: pin_table.Pin
    gmp: pin_table.Pin

    def lines(self) -> list[str]:
        """Return the lines of the manifest that name the pins."""
        return [f"{PIN_NAME} {self.model.commit}", f"{SAIL_TOOL} {self.sail.digest}", f"{GMP_TOOL} {self.gmp.digest}"]


def read_pins(table: tuple[pin_table.Pin, ...]) -> Pins:
    """Return the pins of the library for a host of x86-64.

    Raises:
        ModelError: If the table has no row of one of them, or the row of the model is not a git source
    """
    found = {name: pin_table.find(table, name, "linux-x86_64") for name in (PIN_NAME, SAIL_TOOL, GMP_TOOL)}
    missing = [name for name, pin in found.items() if pin is None]
    if missing:
        raise ModelError(f"{pin_table.PINS_PATH} has no pin {', '.join(missing)} for linux-x86_64")
    model, sail, gmp = found[PIN_NAME], found[SAIL_TOOL], found[GMP_TOOL]
    assert model is not None and sail is not None and gmp is not None
    if model.via != pin_table.Via.GIT:
        raise ModelError(f"the pin {PIN_NAME} of {pin_table.PINS_PATH} has no via=git")
    return Pins(model, sail, gmp)


def default_prefix(pins: Pins, environment: Mapping[str, str] = os.environ) -> Path:
    """Return the prefix that a build reads (the section Prefix).  The directory can be missing."""
    named = environment.get(PREFIX_VARIABLE, "")
    return Path(named) if named else Path.home() / ".local" / f"sail-x86-{pins.model.commit[:7]}"


# ── The manifest ───────────────────────────────────────────────────


def manifest_text(directory: Path, pins: Pins) -> str:
    """Return the manifest of an install: the recipe, the pins, and the SHA-256 of each file in name order.

    Complexity: linear in the bytes of the files.
    """
    from assay.setup import install

    files = sorted(path for path in directory.rglob("*") if path.is_file() and path != directory / MANIFEST)
    rows = [f"file {install.sha256_of(path)} {path.relative_to(directory).as_posix()}" for path in files]
    return "\n".join(["format 1", f"recipe {RECIPE}", *pins.lines(), *rows]) + "\n"


def verify(directory: Path, pins: Pins) -> None:
    """Make sure that an install holds the pins, the recipe and the bytes of its manifest, and no other file.

    Raises:
        ModelError: If the install is absent, or one of them is different
    """
    manifest = directory / MANIFEST
    try:
        found = manifest.read_text(encoding="utf-8").splitlines()
    except OSError:
        raise ModelError(f"{directory} holds no install of {PIN_NAME}") from None
    wanted = manifest_text(directory, pins).splitlines()
    if found == wanted:
        return
    different = sorted(set(found) ^ set(wanted))
    raise ModelError(f"the manifest of {directory} does not agree with the pins and the files: {different[0]}")


# ── The build ──────────────────────────────────────────────────────


def check_host() -> None:
    """Make sure that the host is Linux on x86-64, and that each tool of TOOLS and the patched GCC are there.

    Raises:
        ModelError: If one of them is missing
    """
    host = pin_table.host_platform()
    if host != "linux-x86_64":
        raise ModelError(f"the model runs on linux-x86_64 only, and this host is {host}")
    missing = [tool for tool in TOOLS if shutil.which(tool) is None]
    if missing:
        raise ModelError(f"{', '.join(missing)} is not on PATH.  Install it, then run the command again")
    for compiler in patched_gcc.toolchain_compilers():
        if not compiler.is_file():
            raise ModelError(f"{compiler} is missing.  Build it with `python3 utils/bin/setup gcc PREFIX`")


def generate(source: Path, work: Path, sail: Path) -> None:
    """Generate the C++ code of the model into work/generated, unless the code of this source is there.

    Raises:
        BuildError: If the Sail compiler fails
    """
    generated = work / "generated"
    marker = generated / patched_gcc.SOURCE_MARKER
    key = (source / patched_gcc.SOURCE_MARKER).read_text(encoding="utf-8") + f"{sail.name}\n"
    if patched_gcc.has_marker(marker, key):
        check_report.write_line(f"setup sail-x86: {generated} holds the code of this commit")
        return
    generated.mkdir(parents=True, exist_ok=True)
    check_report.write_line("setup sail-x86: generate the C++ code of the model.  This takes approximately 35 minutes")
    # Sail runs the z3 of PATH, so the z3 of its own release comes first.
    environment = proc.environment({"PATH": f"{sail / 'bin'}{os.pathsep}{os.environ.get('PATH', '')}"})
    patched_gcc.run(
        [
            str(sail / "bin" / "sail"),
            *SAIL_WORDS,
            "--memo-z3-path",
            str(work / "smt_cache"),
            "-o",
            str(generated / "sail_x86_model"),
            "x86.sail_project",
        ],
        environment,
        source / "model",
    )
    marker.write_text(key, encoding="utf-8")


def build_gmp(source: Path, work: Path, jobs: int) -> Path:
    """Build the static library of GMP, and return its prefix.

    The tests of the configure script of GMP 6.3.0 declare functions in the form of C before C23, which GCC 16 refuses
    in its default C23, so the build names the language C17 with the extensions of GNU.  The assembly of GMP is the
    code of one CPU, the CPU of the build host, and its objects have no marks of control-flow protection.  So the
    build takes the C code only, and the install serves each host.

    Raises:
        BuildError: If a step fails
    """
    prefix = work / "gmp"
    c_compiler, _ = patched_gcc.toolchain_compilers()
    words = [
        str(source / "configure"),
        f"CC={c_compiler}",
        f"CFLAGS={' '.join(OBJECT_WORDS)} -std=gnu17",
        f"--prefix={prefix}",
        "--disable-shared",
        "--enable-static",
        "--disable-assembly",
    ]
    marker = prefix / patched_gcc.CONFIGURE_MARKER
    if patched_gcc.has_marker(marker, " ".join(words)):
        return prefix
    objects = work / "gmp-build"
    for directory in (objects, prefix):
        shutil.rmtree(directory, ignore_errors=True)
    objects.mkdir(parents=True)
    environment = proc.environment({})
    patched_gcc.run(words, environment, objects)
    patched_gcc.run(["make", f"-j{jobs}"], environment, objects)
    patched_gcc.run(["make", "install"], environment, objects)
    marker.write_text(" ".join(words), encoding="utf-8")
    return prefix


def include_words(staging: Path) -> list[str]:
    """Return the include options of the installed headers.

    The runtime of Sail has a header elf.h, which must not hide the elf.h of the system.  So its directory comes after
    the directories of the system.
    """
    include = staging / "include"
    return ["-I", str(include), "-I", str(include / "emu-shared"), "-idirafter", str(include / "sail")]


def compile_library(source: Path, work: Path, sail: Path, gmp: Path, staging: Path) -> None:
    """Compile the units of the library, make the extern functions weak, and write staging/lib/libsail_x86.a.

    The archive has one member.  A relocatable link merges the units with the objects of GMP that they call, and it
    keeps each symbol, so a strong definition of a program still takes the place of a weak one.

    Raises:
        BuildError: If a step fails
    """
    objects = work / "objects"
    shutil.rmtree(objects, ignore_errors=True)
    objects.mkdir(parents=True)
    c_compiler, cxx_compiler = patched_gcc.toolchain_compilers()
    environment = proc.environment({})
    runtime = sail / "share" / "sail" / "lib"
    made: list[Path] = []
    for unit in RUNTIME_UNITS:
        made.append(objects / f"{unit}.o")
        patched_gcc.run(
            [
                str(c_compiler),
                *OBJECT_WORDS,
                "-w",
                "-I",
                str(runtime),
                "-I",
                str(staging / "include"),
                "-c",
                str(runtime / f"{unit}.c"),
                "-o",
                str(made[-1]),
            ],
            environment,
        )
    words = [str(cxx_compiler), "-std=c++23", *OBJECT_WORDS, "-w", *MODEL_ISA, *include_words(staging)]
    for name in EXTERN_UNITS:
        made.append(objects / f"{Path(name).stem}.o")
        patched_gcc.run([*words, "-c", str(source / name), "-o", str(made[-1])], environment)
        patched_gcc.run(["objcopy", "--weaken", str(made[-1])], environment)
    made.append(objects / "sail_x86_model.o")
    check_report.write_line("setup sail-x86: compile the model")
    patched_gcc.run([*words, "-c", str(work / "generated" / "sail_x86_model.cpp"), "-o", str(made[-1])], environment)
    merged = objects / "sail_x86.o"
    patched_gcc.run(
        [
            str(cxx_compiler),
            "-r",
            "-nostdlib",
            "-o",
            str(merged),
            *(f"-Wl,-u,{symbol}" for symbol in GMP_CALLS),
            *(str(path) for path in made),
            str(gmp / "lib" / "libgmp.a"),
        ],
        environment,
    )
    # The letter D writes no time and no owner, so the same objects give the same archive.
    patched_gcc.run(["ar", "rcsD", str(staging / "lib" / "libsail_x86.a"), str(merged)], environment)


def copy_headers(source: Path, work: Path, sail: Path, gmp: Path, staging: Path) -> None:
    """Copy the headers of the model, of the runtime of Sail and of GMP into the staging directory.

    A header of the user-mode emulator includes ../emu-shared/NAME, so the two directories keep their names and the
    top directory holds a copy of each header that the generated code names.
    """
    include = staging / "include"
    (include / "sail").mkdir(parents=True)
    shutil.copy2(work / "generated" / "sail_x86_model.h", include)
    for folder in ("usermode-emu", "emu-shared"):
        (include / folder).mkdir()
        for header in sorted((source / folder).glob("*.h")):
            shutil.copy2(header, include / folder)
    (include / "x86-platform-base.h").write_text(
        '#pragma once\n#include "usermode-emu/x86-platform-base.h"\n', encoding="utf-8"
    )
    (include / "x86-platform-impl.h").write_text('#include "emu-shared/x86-platform-impl.h"\n', encoding="utf-8")
    for name in SAIL_HEADERS:
        shutil.copy2(sail / "share" / "sail" / "lib" / name, include / "sail")
    shutil.copy2(gmp / "include" / "gmp.h", include)


def copy_licenses(source: Path, sail: Path, gmp_source: Path, staging: Path) -> None:
    """Copy the license files of the three parts of the library into the staging directory."""
    licenses = staging / "share" / "licenses"
    for folder, files in (
        ("sail-x86", [source / "LICENSE"]),
        ("sail", [sail / "LICENSE", sail / "THIRD_PARTY_FILES.md"]),
        ("gmp", [gmp_source / "COPYING.LESSERv3", gmp_source / "COPYINGv2", gmp_source / "COPYINGv3"]),
    ):
        (licenses / folder).mkdir(parents=True)
        for file in files:
            shutil.copy2(file, licenses / folder)


def probe(staging: Path, work: Path) -> None:
    """Link PROBE with the staged library, and make sure that its one instruction has the length of 2 bytes.

    Raises:
        BuildError: If the program does not link
        ModelError: If the step gives a different length
    """
    unit = work / "probe.cpp"
    unit.write_text(PROBE, encoding="utf-8")
    _, cxx_compiler = patched_gcc.toolchain_compilers()
    environment = proc.environment({})
    patched_gcc.run(
        [
            str(cxx_compiler),
            "-std=c++23",
            "-O1",
            "-w",
            *include_words(staging),
            str(unit),
            "-o",
            str(work / "probe"),
            f"-L{staging / 'lib'}",
            "-static-libstdc++",
            "-static-libgcc",
            "-lsail_x86",
        ],
        environment,
    )
    try:
        completed = proc.run(proc.Command([str(work / "probe")], timeout_s=proc.TOOL_S))
    except proc.ToolFailed as problem:
        raise ModelError(f"the probe of the library cannot run: {problem}") from None
    if completed.exit != 0 or completed.out.strip() != "2":
        raise ModelError(
            f"the probe of the library exits with {completed.exit} and gives {completed.out.strip()!r}, "
            f"and one step of `xor eax, eax` must give 2"
        )


def check_target(prefix: Path) -> None:
    """Make sure that PREFIX is absent, is empty, or holds an install of this module.

    Raises:
        ModelError: If PREFIX holds other files
    """
    if prefix.exists() and not (prefix / MANIFEST).is_file() and (not prefix.is_dir() or any(prefix.iterdir())):
        raise ModelError(f"{prefix} holds files that are not an install of {PIN_NAME}.  Give a different PREFIX")


def publish(staging: Path, prefix: Path) -> None:
    """Move the staging directory to PREFIX, in the place of the install that is there."""
    if prefix.exists():
        retired = Path(tempfile.mkdtemp(prefix=f".{prefix.name}.", dir=prefix.parent))
        os.rename(prefix, retired / "old")
        os.rename(staging, prefix)
        shutil.rmtree(retired, ignore_errors=True)
        return
    os.rename(staging, prefix)


def build(prefix: Path, jobs: int, work: Path | None = None) -> None:
    """Build the library of the model and install it into PREFIX (the section Build).

    Raises:
        ModelError: If a check of the host, of the pins or of the library fails
        BuildError: If a step of the build fails
        InstallError: If the download of Sail or of GMP fails
    """
    from assay.setup import install

    pins = read_pins(pin_table.load())
    check_host()
    check_target(prefix)
    sail = install.install(SAIL_TOOL)
    gmp_source = install.install(GMP_TOOL)
    prefix.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=f".{prefix.name}.", dir=prefix.parent))
    root = (
        work
        if work is not None
        else Path(tempfile.mkdtemp(prefix="crucible-sail-x86.", dir=os.environ.get("TMPDIR") or "/tmp"))
    )
    try:
        root.mkdir(parents=True, exist_ok=True)
        source = root / "src"
        patched_gcc.prepare_source(source, pins.model, [], proc.environment({}), "setup sail-x86")
        gmp = build_gmp(gmp_source, root, jobs)
        generate(source, root, sail)
        (staging / "lib").mkdir()
        copy_headers(source, root, sail, gmp, staging)
        compile_library(source, root, sail, gmp, staging)
        copy_licenses(source, sail, gmp_source, staging)
        probe(staging, root)
        (staging / MANIFEST).write_text(manifest_text(staging, pins), encoding="utf-8")
        staging.chmod(0o755)
        publish(staging, prefix)
        check_report.write_line(f"setup sail-x86: installed {pins.model.commit} at {prefix}")
    finally:
        shutil.rmtree(staging, ignore_errors=True)
        if work is None:
            shutil.rmtree(root, ignore_errors=True)


def print_prefix() -> None:
    """Print the prefix that a build reads, when its install meets the pins.

    Raises:
        ModelError: If the install is absent or does not meet the pins, with the command that makes it
    """
    pins = read_pins(pin_table.load())
    prefix = default_prefix(pins)
    try:
        verify(prefix, pins)
    except ModelError as problem:
        raise ModelError(f"{problem}.  Run: {COMMAND} {prefix}") from None
    print(prefix)


def main(argv: list[str]) -> int:
    """Parse the arguments, and build the library or print its prefix.

    Args:
        argv: The words after `setup sail-x86`

    Returns:
        The exit status (the docstring of the module)
    """
    from assay.core import cli
    from assay.setup import install

    parser = cli.parser("setup sail-x86", "build the library of the formal model of x86-64 from its pinned commit")
    parser.add_argument(
        "prefix",
        metavar="PREFIX",
        nargs="?",
        default="",
        help="the install prefix, by default the one that a build of the tree reads",
    )
    parser.add_argument("jobs", metavar="JOBS", nargs="?", default=None, help="the number of make jobs")
    parser.add_argument(
        "--work", metavar="DIR", default=None, help="keep the trees in DIR, so a second run continues the build there"
    )
    parser.add_argument(
        "--print-prefix",
        action="store_true",
        help="print the prefix of an install that meets the pins, and build nothing",
    )
    options = parser.parse_args(argv)
    if options.print_prefix and options.prefix:
        parser.error("--print-prefix takes no prefix")
    jobs = patched_gcc.default_jobs() if options.jobs is None else options.jobs
    if not str(jobs).isdigit() or int(jobs) < 1:
        parser.error(f"JOBS must be a positive integer, not '{jobs}'")
    try:
        if options.print_prefix:
            print_prefix()
            return 0
        work = None if options.work is None else Path(os.path.realpath(options.work))
        prefix = options.prefix or default_prefix(read_pins(pin_table.load()))
        build(Path(os.path.realpath(prefix)), int(jobs), work)
    except (ModelError, patched_gcc.BuildError, install.InstallError) as error:
        check_report.write_line(f"setup sail-x86: {error}", is_error=True)
        return 1
    return 0
