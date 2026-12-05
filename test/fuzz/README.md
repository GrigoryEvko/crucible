# Crucible fuzz infrastructure

The `test/fuzz/` tree has two types of stress test.

## `property/` — property tests

Each property test runs its properties on the Draw of
`fixy/check/Property.h`.  A failure shrinks to a small input, and the report
gives the name of the property, the run, the shrunk input, and the flags
that give the run again.

```sh
cmake --preset bench-fuzz
cmake --build build-bench-fuzz
ctest --test-dir build-bench-fuzz -L fuzz_property
```

The flag `--scale=K` runs each property K times its stated count, and the
flag `--seed=S` gives each property a new stream.  `loop evidence run search`
gives the two flags to each test with the label `property`:

```sh
./build-bench-fuzz/test/fuzz/prop_recipe_pool_intern --scale=100 --seed=0xDEADBEEF
```

## `boundary/` — boundary harnesses

A boundary is a place where bytes from outside the process become typed
values: a region or branch image, a Cipher store on disk, a federation
entry, a trace file, a session-event log, the
Reed-Solomon and fountain decoders, and the text that the runtime reads
from sysfs, procfs and host tools.  Each boundary has one harness in
`boundary/harnesses/<name>.h`, with two functions:

- `run_<name>(input)` drives the boundary with one input, a
  `View<std::byte const>`.
- `seeds_<name>()` builds the seed inputs with the real writers, and adds
  each crash that a campaign found as a regression input.  It gives a list
  of seeds of the base, each with a `view()` of its bytes.

A harness reports two types of finding.  A sanitizer report is the first
type.  The second type is an accepted value that breaks the claim of its
type, for example a loaded region whose content hash is not the hash of its
operations.  `CRUCIBLE_FUZZ_CLAIM` aborts on it, so a fuzzer records it as a
crash.

Each harness compiles alone into an object library, because two harness
headers can include headers that do not compile together.  Two types of
binary link it:

- `fuzz_<name>`, the fuzz binary.  The ctest entry, label `fuzz_smoke`,
  replays the seeds and then a fixed stream of mutated copies, in a few
  seconds.
- `prop_boundary_harnesses`, which runs every harness on Philox-edited
  seeds.  Its label is also `fuzz_smoke`.

```sh
ctest --preset default -L fuzz_smoke
./build/test/fuzz/fuzz_region --mutate=100000 --crash-file=/tmp/region.crash
./build/test/fuzz/fuzz_region /tmp/region.crash
./build/test/fuzz/fuzz_region --write-seeds=/tmp/region-seeds
```

`--crash-file` writes the input in flight when a claim, a contract or a
sanitizer stops the process.

To add a boundary, write `boundary/harnesses/<name>.h` and add one
`crucible_boundary_fuzzer(<name> <mutations>)` line to
`test/fuzz/CMakeLists.txt`.

A harness holds only types of the base.  `boundary/harness.h` gives the
cursor of an input and the writer of a seed.  `boundary/fuzz_main.cpp` holds
the edges of the foreign ABI, each in an ABI region: the entry of libFuzzer,
the persistent loop of AFL++, main, and the crash path.

## Coverage-guided campaigns: AFL++ with its GCC plugin

The coverage-guided fuzzer is AFL++ with its GCC plugin (`afl-g++-fast`),
built from source against the patched GCC 16.  We use it for these
reasons:

- libFuzzer and the clang instrumentation cannot compile this tree, which
  needs GCC 16 for contracts and reflection.
- The GCC plugin instruments at compile time, so a campaign runs at native
  speed.  QEMU mode is ten to twenty times slower.
- AFL++ persistent mode feeds 10,000 inputs to one process.  `fuzz_main.cpp`
  enters that mode when the binary was built with `afl-g++-fast` and is
  started with no arguments.
- honggfuzz with `-fsanitize-coverage=trace-pc` also works with GCC, but it
  gives no comparison feedback, and the magic numbers and hashes in these
  formats need that feedback.

utils/pins.txt pins AFL++, and one command builds it with the GCC plugin
for the patched GCC of the toolchain file:

```sh
python3 utils/bin/setup install aflplusplus
```

The GCC plugin loads only into the GCC that built it, so a new build of the
patched GCC needs this command again (the built tool of
`utils/assay/setup/install.py`).  The cmplog pass gives the comparison
feedback.

Then `loop fuzz` (`utils/assay/loop/fuzz.py`) builds the instrumented
binaries in a directory you name, writes the seeds, and starts one
`afl-fuzz` instance for each core that you give it, with a time limit:

```sh
python3 utils/bin/loop fuzz BUILD_DIR OUT_DIR HARNESS CORES SECONDS
python3 utils/bin/loop fuzz /tmp/afl-build /tmp/afl-out region 0-15 3600
```

The command keeps the campaign off the cores that the host reserves.  A
campaign that saves a crash or a hang fails, and its report gives the
command that replays the first input.  The next campaign moves each saved
input into `~/.cache/crucible-work/fuzz-campaigns/HARNESS/findings`, and it
gives the queue to the corpus beside it (the kept corpus of
`utils/assay/loop/fuzz.py`).  Minimize each saved input with `afl-tmin`,
find the root cause, and fix it at the boundary.  Then add the input to the
seeds of the harness, as a literal or as a patch to an image that a writer
built, in the commit that fixes the boundary.
