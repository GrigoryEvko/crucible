# Crucible

Adaptive ML runtime. It intercepts framework dispatch and builds content-addressed computation graphs. The compilation of execution plans is planned.

## How it works

Crucible intercepts the ATen dispatcher of PyTorch through `DispatchKey::Crucible`. The key reaches one unboxed recording kernel for each ATen operator of the fork, and a boxed fallback for every other operator. These run on every op: forward, backward and optimizer. Each one writes tensor metadata (168B/tensor), scalar arguments, schema identity and the dispatch-context bits of `op_flags` into lock-free SPSC ring buffers. The trace ring takes one 64-byte cache-line write per op. Each one also redispatches the op, so the backend runs the real kernel on real storage. Mock handles (`CrucibleTensorImpl`) with full tensor metadata, no real storage and no kernel launch are planned.

A background pipeline of four stage threads drains the ring, detects iteration boundaries from signatures of schema and shape hashes, constructs a bidirectional CSR dataflow graph, and builds a content-addressed Merkle DAG. Identical sub-computations produce identical hashes. The kernel reuse across models, runs and organizations that these hashes permit is planned, because no code compiles a kernel at this time. An offline packing computes a static memory plan from dataflow lifetimes, and its pool stands at or close to the least possible size for the recorded order of the operations. A check of each plan against the device memory, which makes OOM structurally impossible, is planned.

The design in `misc/FORGE.md` adds the submission of an `ExecutionPlan` at sync points, through a single doorbell write. An `ExecutionPlan` is a pre-composed vendor pushbuffer with typed `PatchPoint` slots for runtime-mutable scalars and `ChainEdge` semaphores that set the sequence of several plans. In that design, plans are content-addressed and reused across iterations. The per-step CPU cost on the warm path is then the patch writes plus the doorbell. No code builds or submits an `ExecutionPlan` at this time.

## Compilation pipeline

Each frontend has a **Vessel** adapter that intercepts tensor dispatch. The PyTorch Vessel is the only adapter at this time. Adapters for JAX and for a native Python, C++ or Rust API are planned. The PyTorch Vessel records each op and runs it eagerly, as the section above says. In the planned mode, the Vessel returns a `CrucibleTensorImpl` mock handle with full tensor metadata and no real storage. The program then produces graph structure: it launches no kernel, allocates no device memory and calls no vendor library. Captured ops accumulate in lock-free SPSC ring buffers, and the background pipeline folds them into a content-addressed Merkle DAG of `RegionNode`s. The design expresses that DAG in the tensor-level IR of Crucible, **IR001**. IR001 is vendor-neutral by construction: a graph of operator identities from the CKernel taxonomy, interned symbolic shape and stride algebra (`Expr`), and structural extensions (`BranchNode`, `LoopNode`) for dynamic and cyclic computation. These types exist. The background pipeline builds only `RegionNode`s at this time. The regions do not use `Expr`.

**Forge** is the planned vendor-agnostic optimizer that compiles IR001. The design in `misc/FORGE.md` has twelve phases, each with a hard wall-clock budget: canonicalization and analysis of IR001 (A–B), exhaustive rewriting (C), global fusion via DP and ILP (D), and the lowering to **IR002** at phase E. IR002 is a portable kernel-level DAG. Each `KernelNode` matches one of the kernel templates — GEMM, ATTENTION, NORM, REDUCE, COLLECTIVE, MOE_ROUTE, OPTIMIZER, and so on — commits a semantic layout, and pins a `NumericalRecipe`: a 16-byte interned record of accumulator dtype, reduction algorithm, rounding mode, scale policy, and one of four determinism tiers (UNORDERED, ORDERED, BITEXACT_TC, BITEXACT_STRICT). The recipe is the cross-vendor portability contract: the same IR002 kernel produces equivalent results on every supported chip because every backend realizes the same pinned algorithm rather than delegating to a vendor library whose behavior drifts across SDK versions. Phases F and G refine IR002 with concrete tile shapes and a content-addressed static memory plan. In the design, a cross-vendor numerics CI matrix enforces the contract on every merged change. No Forge phase and no compute backend exist at this time, so the matrix does not run. The code holds the `NumericalRecipe` record and the recipe registry in `include/crucible/`. It holds the IR001 operation kinds in `include/crucible/forge/`.

**Mimic** is Crucible's per-vendor backend framework. No kernel backend exists at this time. `include/crucible/mimic/` holds three parts that the backends will share:

- `Fence.h` lowers a fence to x86, Arm or GPU instructions
- `Semaphore.h` gives device semaphores over a host oracle
- `CogMimic.h` gives the projection of a Cog that the cache of compiled binaries uses as a key.

`include/crucible/mimic/_wip/` declares one network backend for each of six vendor families (cpu, nv, am, intel, mellanox, broadcom). None of them has an emit path.

This paragraph gives the design in `misc/MIMIC.md`. Forge's phase H will send each KernelNode, by `TargetCaps::vendor_id`, to the backend of its vendor: NVIDIA, AMD, TPU, Trainium, Cerebras or CPU. Each backend owns its **IR003\***: a machine IR specialized to the vendor's native ISA, with address-space resolution, register allocation, instruction scheduling, and peephole rewriting against a calibrated per-chip latency table. Mimic searches the kernel design space via MAP-Elites guided by a three-tier simulator (fast, medium, accurate; calibrated to 95–98% on Forge-emitted instruction streams), then emits the native binary format — cubin on NVIDIA, HSACO on AMD, TPU executable on Google, NEFF on Trainium, CSL on Cerebras, ELF on CPU. No vendor SDK runtime is linked: each backend ships its own runtime library wrapping kernel-driver ioctls directly, and its own collective library over the native fabric (NVLink, XGMI, ICI, NeuronLink, EFA). Compilation results land in a three-level content-addressed cache: L1 holds vendor-neutral IR002 snapshots and is federation-shareable across installations; L2 holds per-vendor IR003\* snapshots and is reusable across chips within a family; L3 holds compiled bytes per chip. Forge's remaining phases (I–L) assemble the per-kernel results into an `ExecutionPlan`, distribute it across the fleet, and continuously sample hardware counters to compare measured behavior against Mimic's predictions, triggering recalibration or recompilation when drift exceeds tolerance.

## Vessel: PyTorch integration

The PyTorch Vessel is a two-library bridge. `libcrucible_dispatch.so` registers `DispatchKey::Crucible` against a small PyTorch fork patch (one dispatch key, one TLS struct with mode/context/scope fields) and feeds extracted `TensorMeta` plus packed `op_flags` into Vigil's `dispatch_op`. `libcrucible_vessel.so` exposes the C lifecycle API (`create` / `destroy` / `flush` / `export`) against standalone Crucible headers. A Python controller (`crucible_native.py`) handles `DispatchKey::Crucible` enable/disable, module-scope tracking via forward hooks, and training-phase TLS. The planned adapters for JAX and for native Python, C++ and Rust frontends will follow the same pattern.

Python loads the two libraries from `build-release/lib`, or from the directory that `CRUCIBLE_BUILD_DIR` names. Build them with `cmake --preset release && cmake --build --preset release`. The default and tsan presets put ASan or ThreadSanitizer on every target. A library built that way loads only after its sanitizer runtime, so the controller refuses it and says how to rebuild it or preload the runtime.

## Build

C++26. **The patched GCC 16.2.1 is the only supported compiler** — Crucible's safety axioms structurally depend on contracts (P2900R14), reflection (P2996R13), erroneous behavior for uninit reads (P2795R5), and partial program correctness (P1494R5). All four are GCC 16 exclusive. Clang 22 cannot compile the codebase; no fallback is pursued.

The patched compiler is GCC 16.2.1 plus the fixes in `utils/toolchain/gcc/patches`. To build it, run `python3 utils/bin/setup gcc ~/.local/gcc16-patched-p20`. The pin `gcc` of `utils/pins.txt` gives the base commit. The presets use that prefix when `CRUCIBLE_GCC16_PREFIX` and `CRUCIBLE_CXX` are not set. The configure step refuses a compiler that does not have each fix, and it tells you how to build one. CI builds the same compiler with the same command and caches it.

```bash
cmake --preset default && cmake --build --preset default
ctest --preset default          # full suite, parallel

cmake --preset release          # -O3 -march=native -DNDEBUG -g, contracts observe, no LTO
cmake --preset tsan             # ThreadSanitizer on every target
cmake --preset ubsan-strict     # full UBSan on every target, signed overflow undefined
cmake --preset verify           # Release code with every contract clause enforced
```

The build presets set no job count, so Ninja uses its default for the host. The test presets run one job for each core. A `-j N` on the command line of `cmake --build --preset` or `ctest --preset` replaces that count. On a host with little memory for each core, give a smaller N. The heaviest translation unit is `vessel/torch/register.cpp`, and `vessel/torch/CMakeLists.txt` gives its measured time and memory.

### First build on a new host

The host must have Linux on x86_64 or aarch64, Python 3.14 or a subsequent version, 16 GB of memory for 4 jobs, and 60 GB of free disk space.

1. Install the packages that the next steps need. On Fedora 44:

   ```bash
   sudo dnf install git python3 gcc-c++ make flex tar diffutils ninja-build ripgrep rpm cpio \
     gmp-devel mpfr-devel libmpc-devel isl-devel zlib-devel libzstd-devel libbpf-devel
   ```

2. Get the source code:

   ```bash
   git clone https://github.com/GrigoryEvko/crucible && cd crucible
   ```

3. Build the patched compiler and the compiler of the BPF programs. This step builds GCC from its source two times, so it is the longest step. It takes approximately 4 hours with 4 CPUs, and less than one hour with 64:

   ```bash
   python3 utils/bin/setup gcc ~/.local/gcc16-patched-p20
   python3 utils/bin/setup gcc ~/.local/gcc16-patched-bpf-p14 --target bpf-unknown-none
   ```

4. Install the pinned tools of `utils/pins.txt`, and put the pinned CMake and mold first on the `PATH`. This step builds CMake from its source, which takes approximately 40 minutes of one CPU. The presets need CMake 4.3 or a subsequent version:

   ```bash
   python3 utils/bin/setup install
   export PATH="$(python3 utils/bin/setup install --print-bin cmake):$(python3 utils/bin/setup install --print-bin mold):$PATH"
   ```

5. On x86_64, build the formal model of the processor that the tests of the float kernels use. Its compiler takes approximately 35 minutes of one CPU:

   ```bash
   python3 utils/bin/setup sail-x86
   ```

6. Configure, build and do the tests. Without a compile cache, this step takes approximately 84,000 seconds of CPU, which is 6 hours with 4 CPUs:

   ```bash
   cmake --preset default
   cmake --build --preset default
   ctest --preset default
   ```

These notes apply to a new host:

- `python3 utils/bin/setup check` tells you if an installed tool does not agree with its pin.
- The preset `no-bpf` is the build for a host with no libbpf or no BPF compiler. It does not need the second compiler of step 3.
- These packages are optional. With `ccache`, a second build compiles only what changed, also in a different work tree. With `valgrind` and `valgrind-devel`, the build adds the constant-time tests.
- The PyTorch Vessel is a different build. The preset `vessel` needs the wheel of the patched PyTorch 2.16.0 in the virtual environment `.venv-torch-216` of the source root. The wheel carries the two patches of `patches/`. The base, the product library and their tests do not need PyTorch.
- The tests `lowering_probe` and `lowering_probe_self_test` need the cross compiler of aarch64. Without it, they fail, and the message gives the command that builds it.
- In a container of Docker, give the options `--security-opt seccomp=unconfined --security-opt systempaths=unconfined`. Without them, the filter of Docker refuses system calls that approximately 70 tests use. The library itself also runs with the filter.
- `cmake` and `ctest` are sufficient for a build and a test run. The `loop` commands of `utils/bin` add a slot pool and the landing gate for a host that many jobs share.

## Recommended settings

Crucible runs on a Linux host with the settings of the distribution. The settings of this section remove rare pauses of 0.1 to 8 ms that the kernel puts into the threads of a program. They are for the slowest calls. The usual call gains little, except a wake on a core that a busy program shares.

The measured values come from two virtual machines (VMs) with 240 CPUs, 196 GB of memory and Linux 7.2. Each VM runs under KVM on a host with two AMD EPYC 9754 processors.

### Each Linux system that runs Crucible

These settings are for a physical host and for a VM. The values of `kernel.timer_migration` come from reserved cores, and the values of `sched/preempt` from two ordinary cores.

| Setting | Value | Value before | What it removes |
|---|---|---|---|
| `kernel.numa_balancing` | 0 | 1 | The kernel scans the memory of a program in a thread of that program. A thread that held 2 GiB in pages of 4 KiB, and read them, had a pause of about 11 ms about once a second. With the value 0, the kernel did not scan, and the longest pause was 0.5 ms at the median of 6 runs |
| `kernel.timer_migration` | 0 | 1 | The kernel moves the timer of an idle core to a different core, and the thread wakes late. The slowest 0.1 % of the wakes were 0.4 ms late on one VM and 2.3 ms on the other one. With the value 0, they are 0.15 ms late |
| `transparent_hugepage/defrag` | `defer` | `madvise` | A page fault waits while the kernel makes a free block of 2 MiB. On a busy build host, tasks waited for memory in 2.7 % of the time, and in 0.3 % with `defer`. Under many builds, the kernel can then give a program memory of the other memory node, and `numactl --preferred-many=NODE` prevents it |
| `vm.watermark_scale_factor` | 100 | 10 | Together with the next row: the kernel frees memory earlier, in the background. Under a heavy load, a free block of 2 MiB was ready for 94 % of the requests in place of 87 % |
| `vm.min_free_kbytes` | 524288 | 90112 | The reserve of the kernel is 512 MiB. On a host with less memory, use at most 0.3 % of it. With both rows, about 1 % of the memory stays free |
| `sched/preempt` | `full` | `lazy` | A thread that a different core wakes waits for the next tick, when a busy program has its core. Beside a thread that computes, the median of such a wake was 478 us, and it is 8 us with `full`. The slowest 1 % fell from 983 to 370 us, and the slowest 0.1 % stay at about 1 ms with both values |

1. Write the file `/etc/sysctl.d/61-crucible-latency.conf`:

   ```
   kernel.numa_balancing = 0
   kernel.timer_migration = 0
   vm.watermark_scale_factor = 100
   vm.min_free_kbytes = 524288
   ```

2. Write the file `/etc/tmpfiles.d/crucible-latency.conf`:

   ```
   w /sys/kernel/mm/transparent_hugepage/defrag - - - - defer
   w /sys/kernel/debug/sched/preempt - - - - full
   ```

3. Apply the two files. The system also applies them at each start:

   ```bash
   sudo sysctl -p /etc/sysctl.d/61-crucible-latency.conf
   sudo systemd-tmpfiles --create /etc/tmpfiles.d/crucible-latency.conf
   ```

To take the settings back, remove the two files and restart the system.

`sched/preempt` helps a program that shares its cores with other programs. Do not put two busy threads on one reserved core: there, `full` makes the slowest 1 % of the wakes slower (0.6 ms in place of 0.03 ms).

A session of Crucible keeps the scan of `kernel.numa_balancing` out of its recording thread without the setting: the thread has the memory policy `MPOL_LOCAL` while a session is open. The setting still helps in these cases:

- Other threads of the program are busy. They scan too, and a page that they marked costs the recording thread a page fault.
- The program or `numactl` gave the thread a memory policy. Crucible does not change it.
- A filter of system calls refuses the policy. The preset filter of Docker does so for a container without `CAP_SYS_NICE`.
- A thread enters a `CrucibleMode` a second time, or takes one from another thread. Only the open of a session sets the policy.

A pool of worker threads that starts inside of a session inherits the policy, and it keeps the policy after the session. A program that sets `MPOL_LOCAL` itself after the open of a session loses it at the close. `CrucibleNative.memory_policy()` tells which policy the open gave the thread, or why it gave none.

`kernel.numa_balancing = 0` has a price for a program that does not place its memory. The kernel no longer moves the pages of that program to the processor that uses them. `kernel.timer_migration = 0` can cost a little power, because an idle core wakes for its own timers. We did not measure the power.

### Reserved cores

Reserve cores for a program whose slowest call is important, and for benches. The kernel then puts almost no other work on these cores.

1. Add these parameters to the kernel command line. `LATENCY_CPUS` is the list of the reserved CPUs, and `OTHER_CPUS` is the list of all others:

   ```
   isolcpus=managed_irq,domain,LATENCY_CPUS nohz_full=LATENCY_CPUS rcu_nocbs=LATENCY_CPUS irqaffinity=OTHER_CPUS nmi_watchdog=0
   ```

2. Take whole physical cores. Turn off the second hardware thread of each one: write `0` into `/sys/devices/system/cpu/cpuN/online`.
3. Give each thread a reserved core of its own, because the scheduler does not move threads between these cores.
4. Keep all other programs away from the reserved cores with a cpuset partition of the type `isolated`.

`clocksource=tsc tsc=reliable` is correct only when the time stamp counter has a constant rate and is equal on all cores.

### Physical host below a virtual machine

A VM cannot remove the pauses that its host causes. These settings are for the host:

- Set `kernel.numa_balancing = 0`. The scan of the host also stops a vCPU that has a core of its own. One VM had a pause of 2.8 ms about each 2 s, for some tens of seconds at a time. The other one had pauses of 8 ms with the same signs in a trace of the host. With the value 0, no such pause came in 14 minutes on the first VM. Write the setting into a file of `/etc/sysctl.d/` on the host, so that it stays after a restart.
- Reserve the host cores of the latency vCPUs with the kernel parameters of the section "Reserved cores".
- Pin each latency vCPU to one of these cores (`vcpupin`). Pin the threads of the emulator to other cores (`emulatorpin`).
- Give the VM huge pages, and turn off the merge of equal pages for it (`<hugepages/>` and `<nosharepages/>`).
- Show the VM the real caches and the real topology of its cores (`<cache mode='passthrough'/>` and `<topology>`).
- Let the reserved cores use no idle state deeper than C1. Use the governor `performance`, and set the lowest and the highest frequency to one value.

The host does not need `kernel.timer_migration = 0`. One of seven wakes had its timer on a different core there, and it came about 4 us later.

### Hardware counters and BPF

- Set `kernel.perf_event_paranoid` to 2 or less, so that a program can count the hardware events of its own threads.
- The build hosts of this project also set `kernel.unprivileged_bpf_disabled = 0`, for the tests of the BPF programs. Do not set it on a host with users that you do not trust.

### Settings without a gain

- `vm.compaction_proactiveness` and `vm.defrag_mode` can stay at the value of the kernel. A load of 56 compilers gave no case for a change.
- A real-time kernel is not necessary for these results.

## Project layout

```
include/foundation/              Layer 1, namespace foundation: Platform.h macros, Pinned, Simd,
                                 saturated arithmetic
include/foundation/algebra/      Graded<Modality, Lattice, T>, the lattices and the modalities
include/foundation/contracts/    CRUCIBLE_PRE, CRUCIBLE_POST and the decide predicates
include/foundation/diag/         The diagnostic catalog, the fail-closed edges and the row hash
include/foundation/effects/      Effect atoms, effect rows, contexts, capabilities, Computation<R, T>
include/foundation/permissions/  Permission<Tag>, SharedPermission, ReadView, mint_permission_fork
include/foundation/reflect/      Reflection helpers: enum names, type hashes, signatures
include/fixy/                    Layer 2, namespace fixy: the safety wrappers (Linear, Refined,
                                 Tagged, Secret, Machine, Mutation, ScopedView) and the axis table
include/fixy/atoms/              The atoms, each of which relaxes one axis of a binding
include/fixy/concurrent/         SPSC and MPSC rings, permissioned channels, pipelines,
                                 ParallelismRule, Topology
include/fixy/fp/                 Reproducible floating point: one NaN pattern, written-out polynomials
include/fixy/handle/             Handles that a caller sets or publishes one time
include/fixy/os/                 Doors to the operating system: files, maps, sockets, threads, time
include/fixy/session/            Binary and multiparty session types, subtyping, crash-stop
include/crucible/                Layer 3, namespace crucible: the runtime.  Arena, TraceRing,
                                 MetaLog, TraceGraph, MerkleDag, CKernel, Philox,
                                 Serialize, ReplayEngine, PoolAllocator, Vigil, RecipeRegistry
include/crucible/cipher/         The computation cache and its federation protocol
include/crucible/cntp/           The CNTP network transport: congestion control, pacing, FEC
include/crucible/cog/            Hardware identity: NIC setup and audit, TargetCaps, latency tables
include/crucible/forge/          IR001 operation kinds and the network recipe table
include/crucible/mimic/          Fences, semaphores and the Cog projection of the backends
include/crucible/observe/        Metrics, health observations, histograms, synthetic probes
include/crucible/perf/           BPF sensors: scheduler, syscalls, lock contention, PMU samples
include/crucible/topology/       Discovery, Pingmesh, PTP, congestion telemetry
include/crucible/warden/         Deadline watchdog, hardening policy, quarantine, CPU topology
src/                             The .cpp files of the foundation, crucible and crucible_perf
                                 libraries
test/                            Tests of include/crucible and src, the constant-time tests (ct/),
                                 the layer fixtures (layer/) and the session oracle answers
test/fixy/ test/foundation/      Tests of layers 1 and 2, with negative-compile fixtures in neg/
test/*_neg/                      Negative-compile fixtures of layer 3, one directory per subject
test/fuzz/                       Property tests and boundary fuzz harnesses (test/fuzz/README.md)
utils/                           The package assay of the guards and the generators, its three
                                 commands in bin/, the ledgers, the plants and the rule table
utils/tools/                     Hardware probe, row-hash witness, mutation runner, session oracle
utils/toolchain/                 Build script and patches of the patched GCC
vessel/torch/                    The PyTorch Vessel: the dispatch fallback and recording kernels,
                                 the C API, the Python controller
vessel/torch/examples/           Recording scripts.  Their traces go to traces/, which git ignores
patches/                         PyTorch fork patch
bench/                           Micro-benchmarks, with their baselines in bench/baselines/
examples/                        Worked bindings of fixy::fn
cmake/                           Toolchain file, patched-GCC probes, contract semantic, BPF build
crucible/data/                   Network recipe constraints in JSON.  No code reads this file
misc/                            Design specs: CRUCIBLE.md (runtime), FORGE.md (vendor-agnostic
                                 optimizer), MIMIC.md (per-vendor backends), and the mint inventory
papers/                          Whitepaper and yellowpaper, legacy documents that do not agree
                                 with the code
```

## Design principles

**Content-addressed computation.** Same ops + same shapes + same dtypes = same `ContentHash`. `KernelCache` keys on `(ContentHash, RowHash)`. The row hash is the effect row of the region. In the design, reuse is automatic across models, runs and organizations. No code puts a compiled kernel into the cache at this time.

**Observe before optimizing.** Record one iteration as graph structure while the ops run eagerly. The planned mock-tensor handles remove that eager execution and the vendor-library warmup. Compile from concrete shapes and dataflow. No symbolic tracing, no shape inference, no Python AST analysis.

**A spinning foreground, a pipelined background.** The foreground records each op with one cache-line write and one release store. `bench/baselines/<tier>/record_leaf.json` holds the measured cost on each hardware tier. The background is a pipeline of four stage threads: drain, detect, build and publish. SPSC channels connect the stages, and together they build the graph, the DAG and the memory plan. Each stage spins on its input channel. The build stage and the publish stage also share one blocking lock around the bump cursor of the arena. SPSC rings with acquire/release atomics. No mutexes, no condition variables, no OS waits on the hot path.

**Eight safety axioms.** InitSafe (NSDMI on every field), TypeSafe (strong types for all semantic values), NullSafe (`[[nodiscard]]`, span accessors), MemSafe (arena allocation, `= delete("reason")`), BorrowSafe (SPSC ownership protocol), ThreadSafe (acquire/release only), LeakSafe (arena bulk-free), DetSafe (DAG + plan + Philox = bit-identical replay).

**No training/inference distinction.** The compiled DAG is both. In the design, a deploy is a copy of the Cipher.

## License

MIT
