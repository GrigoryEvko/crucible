# The Crucible Runtime
*Adaptive infrastructure for HPC and ML programs.*

> This file is the full reference: the design of each layer, the long code guide and the manual of the guard system. `CLAUDE.md` at the root is the short guide, and it is correct when the two files do not agree. A mark such as §XV or L7 in a comment, or the `doc` field of a rule, names a section of this file.

Three layers: **Hardware** — compute nodes, heterogeneous and replaceable. **The Model** — weights and computation graphs. **Crucible** — the runtime that abstracts hardware, persists state across node failures, and migrates to new devices.

**Scope.** Crucible is for general scientific and commercial high-performance computing (HPC) programs, and also for machine learning (ML) programs. The PyTorch Vessel is the first front-end adapter, and at this time it is the only one. More front-end adapters will follow. Most layer sections of this file describe the ML path, because that path came first.

Python describes. Crucible executes. The 492,000 lines of framework overhead between them become unnecessary. There is no training or inference — there is only a model in Crucible.

## Ontology

| Name | Role | Description |
|------|------|-------------|
| **Safety** | Foundation | The structural guarantee layer: 8 axioms (Init/Type/Null/Mem/Borrow/Thread/Leak/DetSafe), contracts (P2900), reflection (P2996), the wrappers of `include/fixy/` and `include/foundation/permissions/` (Linear, Refined, Tagged, Secret, Permission, SessionHandle, ScopedView, Machine, Monotonic, AppendOnly, WriteOnceNonNull, and the `fixy::ct` constant-time primitives), session-type stack, CSL permissions. Every higher layer inherits correctness from these primitives. |
| **Relay** | Body | Compute node inhabited by a Crucible daemon. Mortal. Replaceable. |
| **Keeper** | Spirit | Per-Relay daemon — self-healing, self-updating, autonomous. `crucible-keeper.service` starts at boot, discovers peers, joins mesh. Executes the runtime observer's advice. |
| **Vigil** | Intellect | The model: DAG, weights, learned knowledge. Named for the Prothean AI. Never sleeps. |
| **Cipher** | Soul | Persistent state — DAG chain, weight snapshots, KernelCache (three-level: L1 IR002 vendor-neutral / L2 IR003\* per-vendor-family / L3 compiled bytes per-chip), RNG state, MAP-Elites archives, calibration data, recipe registry snapshots. Event-sourced. Survives death, reincarnates on new hardware. |
| **Canopy** | Collective | Mesh of Keepers — distributed awareness, gossip, consensus, self-healing. No master node. |
| **Vessel** | Interface | PyTorch — the 2,000+ ATen operators Crucible intercepts via the Dispatcher. |
| **Meridian** | Map | Startup calibration. Measured hardware truth. Discrete-search joint 5D partition optimization (topology, parallelism, communication, placement) over calibrated `CollectiveBenchmarks` + `TopologyMatrix`, driven by `mimic::fast_cost`. Re-solves on topology change or under runtime-detected congestion drift. No external SMT dependency — Crucible ships no Z3, no CVC, no proprietary solver; the partition optimizer is a bounded-depth branch-and-bound over the cost-model surface. |
| **Observe** | Senses | Runtime observation surface: metrics, health observations, synthetic probes, histograms, passive BPF sample streams. It records facts; it does not enforce policy. |
| **Warden** | Enforcer | Bounds-keeping runtime surface: deadline watchdog, hardening policy, hot-region registry, quarantine, socket-lifecycle enforcement hooks, CPU/NUMA selection. It acts on facts owned by Observe, Topology, CNT-P, Cog, and Perf. |
| **Crucible** | Whole | The organism. Everything together. |

---

## L0 — Safety Foundation

**The structural guarantee layer. Every higher layer inherits correctness from these primitives.**

Crucible has no proof-assistant source of truth. Correctness is won by three complementary disciplines: **contracts-enforced invariants** (P2900R14), **linear / refined / session-typed wrappers** over every resource, and **measurement** (Mimic MAP-Elites + calibrated simulators + cross-vendor CI — §L2, §L15). The first two disciplines operate at this time. The measurement discipline is planned, because no compute backend exists. No SMT-proven optimal kernels; no proved-allocators-theorem. What we have instead:

**Eight safety axioms.** InitSafe, TypeSafe, NullSafe, MemSafe, BorrowSafe, ThreadSafe, LeakSafe, DetSafe. Every struct, every function, every edit audits all eight. Contracts (`CRUCIBLE_PRE`/`CRUCIBLE_POST`/`contract_assert` in the function body, §XII), erroneous behavior for uninit reads (P2795R5), reflection-driven hashing (P2996), strong IDs, `std::bit_cast` (with the limits of §IV), saturation arithmetic. Detail catalog in §II of the Code Guide below.

**Safety wrappers.** The value-level wrappers are in `include/fixy/`, in namespace `fixy`. One algebraic substrate unifies them: `Graded<Modality, Lattice, T>` in `include/foundation/algebra/Graded.h`, in namespace `foundation::algebra`. The design is in `misc/25_04_2026.md` §2. Every Graded-backed wrapper exposes a uniform diagnostic surface (`graded_type`, `lattice_type`, `value_type`, `modality`, `value_type_name()`, `lattice_name()`), and most wrappers get it from `fixy::graded_facade` in `include/fixy/GradedFacade.h`. The `GradedWrapper` concept in `include/foundation/algebra/GradedTrait.h` enforces the contract structurally. Adversarial cheat-detection harness at `test/fixy/test_cheat_probe.cpp` (56 cheats, 2 of them admitted and documented).

**Wrapper → substrate map** (each wrapper names its substrate in its `graded_type` member):

| Wrapper | Substrate | Storage regime |
|---|---|---|
| `Linear<T>` (`fixy/Qtt.h`) | `Graded<Absolute, QttSemiring::At<QttGrade::One>, T>` | grade in the type (zero-cost EBO) |
| `Refined<Pred, T>` (`fixy/Refined.h`) | `Graded<Absolute, BoolLattice<predicate_t<Pred>>, T>` | grade in the type |
| `SealedRefined<Pred, T>` | same as Refined; minus `into()` (forces re-construct on mutate) | grade in the type |
| `Tagged<T, Tag>` (`fixy/Tagged.h`) | `Graded<RelativeMonad, TrustLattice<Tag>, T>` | grade in the type |
| `Secret<T>` (`fixy/Secret.h`) | `Graded<Comonad, ConfLattice::At<Conf::Secret>, T>` | grade in the type |
| `Monotonic<T, Cmp>` (`fixy/Mutation.h`) | `Graded<Absolute, MonotoneLattice<T, Cmp>, T>` | grade is the value |
| `AppendOnly<T>` (`fixy/Mutation.h`) | `Graded<Absolute, SeqPrefixLattice<T>, SegmentList<T>>` | grade derived from the container |
| `Stale<T>` (`fixy/Stale.h`) | `Graded<Absolute, StalenessSemiring, T>` | grade stored per instance |
| `SharedPermission<Tag, Brand>` (`foundation/permissions/SharedPermission.h`) | `Graded<Absolute, DualLattice<FractionalLattice>, Tag>` (façade — atomic state in `SharedPermissionPool`) | none: the token is empty, and the pool holds the share count |

The doc-block of `include/foundation/algebra/Graded.h` gives four storage regimes:
- The grade lives in the type and collapses under `[[no_unique_address]]`
- The grade is the value (`L::element_type` is `T`)
- The grade is derived on read (`L::grade_of`)
- The grade is stored per instance.

The first three cost `sizeof(T)`. `test/fixy/test_wrapper_verification.cpp` checks the layout of each wrapper against its regime.

**Structural wrappers — deliberately not graded.** These wrappers follow non-graded disciplines (RAII, typestate, structural constraint) that do not fit the `Graded<M, L, T>` shape:
- `Permission<Tag, Brand>` + `mint_permission_fork` (`foundation/permissions/Permission.h`, `fixy/concurrent/PermissionFork.h`) — CSL frame-rule linear tokens (misc/THREADING.md).
- `SessionHandle<Proto, Resource, LoopCtx, Policy, PS>` (`fixy/session/Handle.h`) — type-state binary and MPST session types in `include/fixy/session/`, namespace `fixy::session` (Honda 1998 / HYC 2008 / Gay-Hole 2005 / BSYZ22 crash-stop). The last parameter threads a CSL `PermSet<Tags...>` through the protocol position. `Send<Transferable<T, X>, K>` consumes `Permission<X>` from the set, and `Recv<Transferable<T, X>, K>` produces it. A `Continue` must see the permission set of its loop entry. A handle at `End` closes only when the set holds no open loan. `mint_permissioned_session` mints a handle with a non-empty set.
- `mint_substrate_session<Substrate, Direction>(ctx, handle)` and `mint_endpoint<Substrate, Direction>(ctx, handle)` (`fixy/channels/SubstrateSessionBridge.h`, `fixy/channels/Endpoint.h`) — the typed-session door over a handle of `PermissionedSpscChannel` or `PermissionedMpscChannel`. The session has the empty permission set.
- `PermissionedMetaLog<UserTag, Brand>` + `metalog_session::{mint_metalog_producer_session,mint_metalog_consumer_session}` (`include/crucible/PermissionedMetaLog.h`, `include/crucible/MetaLogSession.h`) — role-typed foreground append / background drain façade over the production `MetaLog` TensorMeta side-channel. Each session owns its channel handle and has the empty permission set.
- `ScopedView<Carrier, Tag, Brand>` (`fixy/ScopedView.h`) — lifetime-bounded borrow for non-consuming inspection.
- `Machine<State, Edges>` (`fixy/Machine.h`) — type-indexed state machines. An illegal transition is a compile error.
- `OwnedRegion<T, Tag, Brand>` (`fixy/OwnedRegion.h`) — a pointer and a count over one buffer, with the `Permission` that proves exclusive ownership of those bytes.
- `Pinned<T>` (`foundation/Pinned.h`) — address-stability marker (CRTP base).
- `foundation/core/Checked.h` — the compile-time capacity gates `safe_add`, `safe_mul`, `safe_add_all` and `ensure_bytes_fit`. The `checked_*`, `wrapping_*` and `saturating_*` sets are the Scalar family of `foundation/core/Arithmetic.h`.
- `foundation/core/ConstantTime.h` — `ct::select`, `eq` and `less`, branch-free primitives for crypto paths and Cipher key handling.
- `foundation/Simd.h` — SIMD primitives (§VIII).

Plus `WriteOnce<T>` / `WriteOnceNonNull<Ptr>` / `BoundedMonotonic<T, Max, Cmp>` / `OrderedAppendOnly<T, KeyFn, Cmp>` / `AtomicMonotonic<T, Cmp>` in `fixy/Mutation.h`. No lattice grades them. Each one declares an identity that `foundation/diag/RowHash.h` folds, and the `mint_*` function beside each class is its one door.

**Verification harness.** `test/fixy/test_wrapper_verification.cpp` is a single TU that asserts the cross-wrapper properties of the fixy wrappers: the diagnostic surface, sizeof and triviality per storage regime, cross-composition, and distinct nesting orders. `test/fixy/test_cheat_probe.cpp` runs 56 adversarial cheats against the concept. The build succeeds only when the concept rejects each cheat, or when the file documents the cheat as admitted.

**The linear marker.** `include/foundation/Linear.h`, in namespace `foundation::linear`, gives the marker of a linear class: the P3394 annotation `[[= ::foundation::linear::linear{}]]`. Reflection reads the annotation, and the quarantine plugin reads the same annotation in the tree of GCC, so no macro writes it. The seven rules of the family linear of the plugin read it (`utils/tools/quarantine/linear.cpp`). A class is linear when it has the annotation, or when it can move and holds a linear base or member by value. A class that cannot move, such as a `Pinned` class, is not linear by its members, because its destructor is the door at the end of its scope. `is_linear_v<T>` refuses a marked class that is trivially copyable or copy constructible, or whose move constructor or destructor can throw. The annotations `authority`, `drop_door`, `detach_door` and `scope_end_door` name the doors, and `drop()` ends a linear value with no report.

These classes have the annotation:
- `Linear<T>` and `Permission<Tag, Brand>`
- The loan `ReadLoan`, the parked token `LentPermission` and the receipt `Disjoint`
- The session markers that hold a token or a loan
- The right of one slot to arrive: the `LatchArrival` of a `CountLatch`, the `BarrierSeat` of a `TreeBarrier` and a `CentralBarrier`, and the `PartySeat` of a `Phaser`
- The ends of a merge channel: the `MergeProducer` of each lane and the one `MergeConsumer`
- Each handle or owner that holds a token.

The move constructor and the destructor of a token are trivial, so the ABI passes a token in a register. The move assignment is user-provided, so `std::bit_cast` cannot make a token from bytes. A token is an implicit-lifetime type, and the annotation `foundation::lifetime::no_start_over_bytes` refuses the checked lifetime start. A handle or an owner that holds a token gives the token back through its door `release()`. The `Option` and the `Result` of `include/foundation/core/Choice.h` give a linear payload or a linear error only through a consumer that takes them as an rvalue.

The rule `must-consume` walks the paths of each body, and it reports each linear local, and each linear parameter by value or by rvalue reference, that a path does not use exactly one time. It is in report mode: `utils/ledgers/must-consume.txt` counts its lines in each directory and kind, and a count can only fall. A door ends each linear value of its frame: a function with the annotation `drop_door` or `detach_door`, and each function that a `linear-door` row of `utils/rule-table.txt` names. The end of the scope of a class with the annotation `scope_end_door` is a door too. A move of each linear field of an object consumes the object, also of each field of a base that is linear by its parts, such as a part of a `Record`. The move of the reference that an accessor such as `operator*` gives consumes the field that each return of the accessor gives, or else the object. The move of an empty token into an element of a braced list consumes the token, also when the front end drops that element from the tree. A capture by reference hides each later consume, so the captured object gives no line.

The six rules of the shapes read each class, signature and body that `must-consume` reads, and they are in report mode with a ledger of the same form:
- `linear-containment`: a class that holds a linear part, cannot move and has no door at the end of its scope, a class that holds a linear part and has a user-provided copy, and a declaration whose type holds a class of the library with a linear argument, such as `std::optional` or `std::pair`
- `linear-capture`: a capture by reference of a linear object
- `drop-door`: an assignment over a linear member, element or object behind a reference, and a destructor call or a delete-expression of such an object, outside a door
- `brand-escape`: a fresh brand that leaves the scope that made it, in a return type, a member, a static object, an alias outside a body, or the type of a local container or function pointer. A brand that a template argument of the function or of its class gave, also through the type of a value argument such as a function pointer, is no finding. A scope brand, which `CRUCIBLE_SCOPE_BRAND` of `include/foundation/Brand.h` marks with the annotation `foundation::brand::scope_brand`, is the brand of `mint_branded_scope`. An object of static or thread storage duration that holds it, and a result of its mint that holds it, is a compile error in each build, also when a template argument gave the brand
- `brand-reentry`: a call with a branded argument whose callee can reach the function that minted the brand again, in the call graph of the unit.

**Soundness via measurement, not proof.** In the design, numerical correctness lives in the cross-vendor CI matrix (MIMIC.md §41): every IR002 kernel × recipe × backend runs on real silicon, outputs are compared pairwise against a CPU scalar-FMA oracle, tolerance enforced per the recipe's declared `ReductionDeterminism` tier (UNORDERED / ORDERED / BITEXACT_TC / BITEXACT_STRICT). A backend that violates tolerance will fail the build. The `BITEXACT_TC` tier has a hardware limit, and §L2 states it: FP16 and BF16 tensor-core fragments are not bit-identical across vendors. No compute backend exists at this time, so the matrix does not run.

**No external SMT dependency.** Crucible ships no Z3, no CVC5, no third-party SMT solver. At this time, the `verify` CMake preset builds Release code with every contract family armed. An internal small-SMT solver for that preset is deferred. It will discharge residual integer / Presburger obligations only — bounds, divisibility, modular arithmetic, the same narrow scope TVM Analyzer (PR #1367) uses. Its planned budget is 5 ms per query, not on the hot path. Out of scope (and never planned): kernel-optimality proofs, floating-point reasoning, cost-model decidability. Those are measurement problems for the planned cross-vendor CI harness (MIMIC.md §41), not theorem proving.

**Capability tags.** `include/foundation/effects/Effect.h`, in namespace `foundation::effects`, defines three groups. The first is the `Effect` enum of eight atoms (Alloc, IO, Block, Bg, Init, Test, Nondet, Div). The second is the value-level tags `cap::Alloc`, `cap::IO`, `cap::Block` and `cap::Nondet`, which the namespace re-exports as `Alloc`, `IO`, `Block` and `Nondet`. The third is the context classes `Bg`, `Init` and `Test`. A context holds its value atoms as empty `[[no_unique_address]]` fields (`bg.alloc`, `bg.io`, `bg.block`, `bg.nondet`), so the tags cost nothing at run time.

Only `mint_context<Ctx>(key)` builds a context, and only the owner of a key can build the key. The rows of the kind `door-use` in `utils/ledgers/owners.txt` list the entry points that use the two production doors. The tags and the contexts are NOT F\*X proof obligations. They are C++-level capabilities enforced at compile time. Production call sites spell them `::foundation::effects::*`.

**Met(X) effect rows.** `include/foundation/effects/Row.h` gives `Row<Es...>`, the `Subrow<R1, R2>` concept, and `row_union_t / row_difference_t / row_intersection_t`. `include/foundation/effects/Computation.h` gives the `Computation<Row, T>` carrier with `mint_computation / mint_computation_in_ctx / extract / weaken / map / then` per Tang-Lindley POPL 2026 / `misc/25_04_2026.md` §3.2. `include/foundation/effects/Ctx.h` gives `Ctx<Cap, Row>` and the gates `CtxAdmits` and `CtxOwnsCapability`. The production hot paths take a value-level tag parameter (for example `::foundation::effects::Alloc a`), and they do not return a `Computation<Row<...>, T>`. Tests: `test/foundation/test_effects_core.cpp`, `test/foundation/test_capability.cpp`, `test/foundation/test_computation.cpp`, `test/foundation/test_ctx.cpp`, and the `neg_computation_*` fixtures in `test/foundation/neg/`.

---

## L1 — Hardware

**Compute hardware. Heterogeneous, replaceable.**

This section is the design. No code reads NVML, sends health data to a Keeper or runs Mimic at this time. The Keeper is planned (Phase 5), and the Mimic backends are planned (MIMIC.md).

GPUs are ecosystems: tensor cores (1000 TFLOPS FP16 on H100), scalar ALUs (60 TFLOPS), four-level memory hierarchy (registers → shared memory → L2 → HBM), power envelopes. Gap between theoretical peak and achieved: 40-70%.

**Multi-vendor:** NVIDIA (sm_86/89/90/100), AMD (gfx1100/942), Intel XMX, Apple AMX, Google TPU MXU. Same computation described once in the Merkle DAG; different Mimic-compiled native-ISA kernels per (content_hash, device_capability). See MIMIC.md for per-vendor backends.

**Power management:** NVML exposes clocks, power, temperature, ECC errors. Memory-bound phases don't need full core clock — drop 30% for zero perf loss, significant savings.

**Health monitoring → Keeper:** ECC error trends, thermal throttling, clock degradation feed into the Keeper. A failing GPU gets load-reduced, data pre-replicated to healthy Relays (L13 Distribution, RAID). State is already replicated before failure completes. New hardware → fresh Keeper discovers mesh and Cipher → Mimic re-runs MAP-Elites (warm-started from the nearest-family archive in Cipher) for the new device → reshards for new topology → resumes exactly.

---

## L2 — Kernels

**Calibrated-optimal computation. Measured, not proved.**

Current frameworks: static lookup (op + dtype → library kernel). Same kernel for 64×64 and 8192×8192, A100 and 3090, contiguous and transposed. No adaptation.

**Forge + Mimic replace the vendor stack (planned).** In the design, `Forge` (vendor-agnostic optimizer, FORGE.md) lowers the IR001 tensor DAG to the IR002 portable kernel DAG with a pinned `NumericalRecipe`. The same IR002 kernel then gives bit-exact results, or results inside a bound in units in the last place (ULP), on every supported chip. The numerics paragraph of this section states the limit for tensor-core fragments. `Mimic` (per-vendor backend, MIMIC.md) will emit native ISA from IR002, with one backend for each target: Hopper/Blackwell SASS, CDNA3+/RDNA3+ AMDGPU, a TPU executable, NEFF for Trainium, and a CPU reference oracle. No Forge phase and no compute backend exist at this time. `include/crucible/forge/` holds the IR001 operation kinds and the network recipe table. `include/crucible/mimic/` holds `Fence.h`, `Semaphore.h` and `CogMimic.h`. `include/crucible/mimic/_wip/` declares one network backend for each of six vendor families. None of them has an emit path. No vendor libraries: zero cuBLAS, zero cuDNN, zero NCCL, zero libtpu — only kernel-driver ioctls.

**MAP-Elites kernel search** (planned, MIMIC.md) replaces autotuning. Six behavior axes (occupancy, register usage, smem usage, pipeline depth, MMA shape family, warp-group split) × 8 buckets each = ~260K cells, typically 500-5K populated per kernel family. Per-vendor three-tier simulator (fast ~1-5 ms / medium ~10-30 ms / accurate ~100-500 ms) calibrated to 95-98% against real silicon via hardware-counter probes (CUPTI / rocprof / PJRT profiler / neuron-profile). Insight-driven mutations — structured diagnostics (WGMMA_UNDERUTILIZED, REGISTER_PRESSURE_HIGH, L2_QUEUE_SATURATED, ~40 kinds) map to concrete mutation operators. Hybrid mode validates top-K archive cells on real hardware.

**Cross-vendor numerics CI (MIMIC.md §41, planned)** will enforce the portability contract. Every (KernelKind × NumericalRecipe × target) triple compiled, executed, output-compared pairwise against CPU scalar-FMA oracle. `BITEXACT_STRICT` permits a difference of 0 bytes, and `ORDERED` permits the tolerance of its recipe. A backend that violates tolerance will fail the build. The CI does not run at this time, because no compute backend exists.

**The limit of `BITEXACT_TC`.** `include/crucible/NumericalRecipe.h` defines `BITEXACT_TC` as short tensor-core fragments with a pinned outer scalar reduction, and at most one ULP of difference. That bound holds only for exact fragments: integer matrix multiply-accumulate (MMA), FP64 or FP32 MMA, or inputs split so that each product is exact. FP16 and BF16 tensor-core fragments are not bit-identical across vendors or across GPU generations. Their fused width, the truncation of the fused sum and the rounding are different for the same inputs.

Bit-accurate models of ten GPU architectures (MMA-Sim, arXiv 2511.10909) and the FTTN tests (arXiv 2403.00232) show this. In MMA-Sim, only FP64 and FP32 MMA agree on every architecture. Thus, the starter recipes `f16_f32accum_tc` and `bf16_f32accum_tc` in `include/crucible/RecipeRegistry.h` have `UNORDERED`, and not `BITEXACT_TC`.

**KernelCache:** a lock-free open-addressing hash table in `include/crucible/KernelCache.h` that maps (content_hash, row_hash) → CompiledKernel. The row hash is the effect row of the region, so two regions with identical ops and different rows take different slots. Content-addressing: identical ops on identical shapes produce identical hashes. No production code reads or writes the table at this time, because no code compiles a kernel: `CompiledKernel` has a declaration and no definition. The reuse across runs, models and organizations, the variants for each device and the growth across restarts are planned.

**Stream parallelism (planned):** DFG reveals independent ops → launch on different CUDA streams → concurrent SM execution. Schedule compiled statically from topological sort + earliest-start-time assignment. Zero scheduling overhead at runtime.

**Deterministic Philox RNG:** cuRAND is hardware-dependent — different sequences on H100 vs 3090. `include/foundation/core/Philox.h` gives Philox4x32 of the Scalar family: counter-based, platform-independent, stateless. `Philox::op_key_det` of `include/crucible/Philox.h` derives the key of an op from `(master_counter, op_index, content_hash)`. In the planned kernels, each thread computes `philox(thread_idx, op_key)` — ~10 integer instructions in registers. For memory-bound kernels like dropout: runs free in otherwise-wasted ALU cycles. No kernel uses it at this time, because no compute backend exists. Same (counter, key) → same bits on any architecture.

**Kernel fusion (planned):** adjacent ops with single producer-consumer chain fuse into one kernel keeping intermediates in registers/shared memory, eliminating HBM round trips. Decision from DFG topology at compile time.

In the design, KernelCache is part of the **Cipher** — write-once, persists across reincarnations. At this time the Cipher stores regions of the DAG, the head hash and a log of committed steps on a local disk (`include/crucible/Cipher.h`). It holds no kernel.

---

## L3 — Memory

**Where tensors live. 2ns allocation vs 2000ns.**

PyTorch's CUDACachingAllocator: freelist search, splitting, coalescing, mutex contention. 200-2000ns/alloc. For 1000-op models: ~2000 allocs/iter × 500ns = 2ms pure overhead = 13% of a 15ms iteration.

**Crucible: static memory plan** from DFG lifetimes. Background thread computes offline:
- Birth = producer op index; Death = last consumer op index; Size = shape × dtype, aligned 256B
- A packing in one fixed order (larger size, longer life, earlier birth, lower slot id): each slot takes the lowest offset that is free over its whole life. A proof pass then makes sure that no two slots with overlapping lives share a byte
- The load is the largest sum of the bytes that live at one op, and no pool is smaller. `include/crucible/PlanLoad.h` measures the pool of a plan against it
- Output: `MemoryPlan { slots, pool_bytes, num_slots, num_external, ... }`, where each `TensorSlot` holds `offset_bytes`, `nbytes`, `birth_op` and `death_op`

`PoolAllocator` makes one aligned host allocation of `pool_bytes` when a region becomes active. Every "allocation" = `base_ptr + offset`: no mutex, no fragmentation, no contention. Plan is read-only at runtime. The PyTorch Vessel puts no tensor there at this time, because COMPILED mode still does each operation eagerly (refer to L4). The device pool, one `cudaMalloc(pool_bytes)` for each plan, is planned.

**Deterministic:** same DFG → same plan → same addresses. When compiled kernels use the plan (planned), this removes the history-dependent allocator non-determinism of PyTorch. **Arena allocator** for DAG metadata: bump-pointer, ~2ns/alloc. `BumpArena::with_epoch` ends at one time each byte that the arena gave out during its body, and the arena keeps its blocks for the next epoch (`include/foundation/core/BumpArena.h`). **Aliased tensors** (views, transposes): one offset for base storage, aliases reference with different (offset, sizes, strides). Zero-cost. **Dynamic shapes:** new plan built by background thread, swapped atomically at iteration boundary.

**Automatic activation checkpointing** (planned) from measured data:
```
For each forward activation needed in backward:
    if store_cost / recompute_cost > threshold: recompute
    else: store
```
Per-tensor, optimal, no manual `torch.utils.checkpoint()`. Threshold adapts to memory pressure.

**Per-Relay planning (planned):** same DFG, different plans per device capacity (H100 80GB vs 3090 24GB vs MI300X 192GB). Memory heterogeneity handled by adapting the plan.

**OOM is structurally impossible (planned, Phase 5).** In the design, the Keeper has the plan BEFORE execution. One check: `plan.pool_bytes ≤ device_memory - reserved`. If it won't fit: adapt plan first (more checkpointing, smaller batch, offload optimizer state), then proceed. `cudaMalloc` never fails. **Predictive adaptation:** track pool_bytes growth across iterations, extrapolate, preemptively adapt before limits approach.

---

## L4 — Operations

**The atomic unit. What happens when Python says `x + y`.**

Every PyTorch op dispatches through the Dispatcher's priority-ordered function pointer table. `DispatchKey::Crucible` intercepts each operation above the backend keys. The patched PyTorch fork adds that key, and `vessel/torch/register.cpp` registers one recording kernel for each ATen operator of the fork.

**RECORD mode** (6 steps). `bench/baselines/<tier>/record_leaf.json` gives the measured costs of the recording path on each hardware tier (`cmake/HostTier.cmake`), without the eager execution of step 3:
1. Snapshot input TensorMeta (shapes, strides, dtype, device, data_ptr). Handle TensorList unpacking. Encode scalars as int64 (up to 5 inline).
2. Compute schema_hash (op name) and shape_hash (input sizes).
3. Execute eagerly via redispatch.
4. Snapshot output TensorMeta.
5. Append to MetaLog (an SPSC buffer of 1M entries at 168 bytes each, about 176 MB).
6. Record to TraceRing (64-byte cache-line-aligned entry).

**COMPILED mode, as built.** The backend still does each operation immediately, in eager mode. The kernel in `vessel/torch/record_kernel.h` redispatches the operation first, and then it gives the trace entry to `Vigil::dispatch_op`. The Vigil compares the schema hash and the shape hash with the next operation of the compiled region, and it moves the replay cursor forward. If the hashes are different, the Vigil tries a cached region that agrees with the operation at that position. If no cached region agrees, the Vigil changes to RECORDING mode and does not record the divergent operation.

**COMPILED mode, as planned** (Phase 4 of the Development Plan, ~2ns total):
1. Advance op index
2. Check guard: `compiled_trace[idx].schema_hash == current?` — if not, DIVERGE
3. Push pre-allocated shadow handles (a shadow TensorImpl with correct metadata, pointing into memory plan)
4. Return. No execution, no allocation.

In the plan, the compiled kernels operate on GPU streams, independently of Python.

**Graduated divergence detection:**
- schema_hash mismatch → hard diverge, immediate eager fallback
- shape_hash mismatch → hard diverge (dynamic shapes changed)
- scope_hash mismatch → soft warning (different module, same ATen op)
- callsite_hash mismatch → softest warning (refactored code, identical behavior)

The replay guard compares only the schema hash and the shape hash. The two warnings on the scope hash and the callsite hash are planned, and no code gives them.

Pre-emptive: prepare the eager path before the guard confirms a divergence. At this time the eager path always runs first, because COMPILED mode redispatches each operation.

**Matrix structure discovery per layer (planned):**
- Full-rank → dense matmul
- Low-rank (r << d) → A(d×r)·B(r×d), 2× cheaper at r=d/4
- Near-Toeplitz → depthwise conv + correction, 10× cheaper
- Sparse (>95%) → cuSPARSE
- Block-diagonal → smaller independent matmuls

In the design, replacements are DAG branches with quality verification.

**Communication ops** (all_reduce, all_gather, etc.) that go through the Dispatcher outside the aten namespace reach the boxed fallback of `vessel/torch/crucible_fallback.cpp`. The fallback records them on the same path as the other ops. In the design, the recording pipeline is **event sourcing**: the Cipher persists the event log for deterministic replay and reincarnation. At this time `Vigil::persist` stores the active region in the Cipher and moves its head, and `Vigil::load` activates the head region again.

No training/inference distinction at L4 — same fallback, same recording, same compiled execution.

---

## L5 — Tensors

**Metadata, shadow handles, and the latent space.**

**Shadow handle (planned, Phase 4).** No shadow handle exists at this time, and COMPILED mode gives real tensors (refer to L4). The plan: a real PyTorch tensor with correct metadata (shape, strides, dtype, device) but storage points into pre-planned memory pool. Data written asynchronously by compiled kernels. Python holds the shadow, inspects metadata, passes to next op (which returns another shadow in COMPILED mode). Not a future — a full TensorImpl with `DispatchKey::Crucible`.

**Sync points** (in the plan, the only moments Python blocks): `.item()`, `.cpu()`, `.numpy()`, `print()`, conditionals on values, unrecognized ops. Everything else is shadow. 1000 ops with 1 `loss.item()`: 999 shadow returns (~2μs) + 1 sync (~10μs). Python wall time: ~12μs vs ~15ms eager.

**TensorMeta:** 168 bytes/tensor (`include/crucible/TensorMeta.h`) — sizes[8], strides[8], data_ptr, ndim, dtype, device_type, device_idx, layout, requires_grad, flags, output_nr, storage_offset, version, storage_nbytes, grad_fn_hash. Lives in MetaLog parallel to TraceRing. In the plan, sparse tensor shadows (COO, CSR/CSC/BSR/BSC) extend the same pattern.

**Latent space is observable** (planned; during recording, actual data is available). No code does these analyses at this time:
- **Intrinsic dimensionality:** PCA on activations reveals effective rank per layer. A 4096-dim state might use only 600 dims → 3496 wasted.
- **Dead dimensions:** per-dimension variance < ε → carries zero information → maskable (20% savings if 847/4096 dead).
- **Representation collapse:** CKA ≈ 1.0 between adjacent layers → redundancy → prune or add auxiliary loss.
- **Representation steering:** direction vectors (mean truthful - mean hallucinated activations) added at inference for behavior control. One vector addition per layer, negligible cost.
- **Manifold Mixup:** interpolate hidden states between samples at intermediate layers → new training signal from latent geometry.
- **Tensor provenance:** complete causal ancestry through DFG — trace any output back to root cause.

In the plan, shadow handles are mode-agnostic: training and inference produce identical objects.

---

## L6 — Graphs

**The skeleton. Dataflow, aliases, edges, and cycles.**

**TraceGraph:** bidirectional CSR property graph from one iteration. Nodes = ops, edges = relationships:
- **DATA_FLOW:** data_ptr tracking via PtrMap (open-addressing, at least 4096 slots, a reused heap buffer that grows). Output ptr matches input ptr → producer-consumer edge.
- **ALIAS:** same data_ptr from different ops → view/in-place → shared storage.

Each node carries: schema/shape/scope/callsite hashes, TensorMeta arrays, scalar args, grad/inference flags. Built in single pass, O(V+E) via counting sort. ~50-100μs for 1000 ops.

**IterationDetector:** each key mixes the schema hash and the shape hash of one op, and the window of an op is the K=5 keys that end at it. A table of window fingerprints gives the earlier copies of each window, so a period can start at any op. An earlier copy proposes a period P. The detector accepts P only when the P ops before the window equal the P ops before those. The history is a ring of at most 2^19 ops, so P is at most `MAX_PERIOD` (262,141 ops). A longer period gets no boundary.

**LoopNodes for cyclic computation:** wraps acyclic body with feedback edges + termination (Repeat(N) | Until(ε)). `LoopNode` and `make_loop` are in `include/crucible/MerkleDag.h`. No production code builds a LoopNode at this time, so the uses that follow are planned:
- **Compiled recurrence:** RNN as one body × 1000 reps, no Python per timestep
- **Convergence execution:** DEQ fixed-points, diffusion denoising — stop when converged
- **Cross-iteration pipelining:** overlap N+1's forward with N's optimizer via double-buffering
- **Nested loops:** DiLoCo inner/outer as nested LoopNodes, independently compilable
- **Self-referential:** Crucible's own autotuning loop as a LoopNode

Graph's fixed execution order is a pillar of deterministic replay.

---

## L7 — The Merkle DAG

**Content-addressable, versioned computation graph.**

Central data structure. L3-L6 feed in at this time. In the design, L1 and L2 also feed in, and L8-L16 read and modify the DAG. L0 does not prove correctness: its contracts and safety wrappers are the discipline that the DAG code obeys. At the same time, the DAG is the computation specification, the compilation cache key, the guard system and the versioning mechanism. Its use as the deployment artifact is planned (Phase 5).

**RegionNodes:** compilable op sequences. **content_hash** = hash(schema_hashes, input shapes/strides/dtypes/devices, scalar values). Identical computation → identical hash, even across models. **merkle_hash** = content_hash + child hashes → O(1) equality for entire subtrees (like git commits).

**BranchNodes:** dynamic behavior. Guard = the op sequence itself. Mismatch at op N → branch arms for different paths. Both arms independently compilable. Shared suffixes share content_hashes and kernels. `BranchNode` is in `include/crucible/MerkleDag.h`, and `add_branch` is in `include/crucible/KernelCache.h`. No production code calls `add_branch` at this time. At a divergence, the Vigil looks for another region in the region cache (`include/crucible/RegionCache.h`).

In the design, BranchNodes are THE mechanism for everything that changes: architecture mutation (L10), attention replacement (L9), hyperparameter changes (L11), continuous learning (L14). Every adaptation is a branch. Every branch is versioned and rollbackable.

**KernelCache:** (content_hash, row_hash) → CompiledKernel, with lock-free reads (refer to L2). The persistence across runs, models and organizations is planned. In the design it is the **computation genome**, and every run enriches it.

**Atomic swaps:** background thread builds new DAG structures → one atomic pointer swap at iteration boundary → zero-downtime activation. At this time the mechanism activates a new region with its memory plan. `Vigil::rollback` uses the same mechanism. The branch swaps, the topology changes and the coordination across Canopy at one iteration boundary are planned.

**The DAG IS the Vigil.** No torch.export(), ONNX, TorchScript. Same DAG trains and serves. A deploy that copies the Cipher to a Relay is planned (Phase 5).

**The DAG IS the audit trail.** Root merkle_hash captures entire computation state. The walk that finds a divergence in O(log N) is planned. The merkle hash mixes with fmix64, which is not a cryptographic hash, so a cryptographic provenance for regulatory compliance is planned too.

**Git operations on models (planned):** diff (which regions changed), merge (non-overlapping clean, overlapping = conflict), bisect (binary search through versions for regression), cherry-pick (select specific region updates), blame (trace value through version history).

**LoopNodes in the DAG:** cycle semantics within acyclic hash framework. `merkle_hash = hash(body.content_hash ⊕ "loop" ⊕ feedback_signature ⊕ termination)`. Transforms DAG from computation snapshot to computation PROGRAM. No production code builds a LoopNode at this time (refer to L6), so a training run as one compact cyclic graph is planned.

---

## L8 — Tokens

**Input granularity. Matching compute to information density.**

Fixed tokenization violates information theory. A blank wall gets same compute as a circuit diagram. Shannon: minimum bits = entropy. Crucible observes information density at runtime:

**Token merging (proven):** pairwise cosine similarity between adjacent representations after layer N. Similarity > threshold → merge (average). 40-50% reduction, <0.5% accuracy loss (Bolya et al. 2023). Crucible makes it **adaptive per-input per-layer** — ocean photo merges 80% at layer 2; circuit diagram merges 5%. Attention is O(n²), so 4× fewer tokens = 16× less attention. DAG BranchNode for merge/no-merge.

**Early exit per token (proven):** measure ||h_N - h_{N-1}|| per token. Below threshold → freeze, skip remaining layers. Bucket tokens into convergence groups for batch efficiency. Average tokens converge around layer 4-6: 50-60% compute savings.

**Adaptive patching (images):** quadtree decomposition by information content (gradient magnitude, frequency, entropy). Rock photo → 8-16 tokens. Blueprint → 256-512. Compiled as a LoopNode.

**Variable-length batching:** pack sequences contiguously, compile kernels for ragged shapes with known offsets. Complexity hidden below the model.

**Per-token precision:** high-information tokens in FP16, low-information in INT8/INT4. Separate kernels per precision group.

**Extensions:** video (delta frames like H.264), audio (coarse for silence, fine for transients), time series (one token for flat, many for spikes).

---

## L9 — Layers

**Attention replacement, local learning, per-layer gradient strategy.**

Crucible groups ops by scope_hash and analyzes each layer independently. Layers are NOT uniform.

**Attention head classification** (from recorded attention matrices, mutual information with input):
- **Positional (~60%):** diagonal band, content-independent → depthwise conv, O(n·k) vs O(n²), 32× cheaper for k=64, n=4096
- **Global (~15%):** attend to fixed landmarks (BOS, separators) → gather + broadcast, O(n), 4096× cheaper
- **Averaging (~10%):** high-entropy uniform attention → mean pooling, O(n)
- **Dead (~5-10%):** near-zero output/gradient → remove entirely
- **Content-routing (~10-15%):** sparse, input-dependent, genuinely need attention → keep, or replace with hash-routing / iterative message passing

**Iterative message passing** for routing heads: k-nearest-neighbor exchanges for log₂(n/k) rounds. O(n·k·log(n/k)) vs O(n²). For n=1M: 1100× cheaper. Hash-accelerated: LSH to find similar tokens per round.

Result: 144-head transformer evolves to ~85 sparse-attention + 15 conv + 20 pool + 10 removed + 14 message-passing. Total attention cost drops ~60%.

**Local losses:** insert per-layer learning signal via DAG modification — small MLP probes predicting final output. Gradient path: 1 layer deep, no vanishing. Options: predictive coding, contrastive (InfoNCE), reconstruction, Forward-Forward (Hinton 2022). Type can differ per layer.

**Per-layer gradient strategy** (from measured SNR, Jacobian rank, gradient norms):
- Last 2-4 layers: standard backprop (high SNR)
- Middle layers: K-FAC natural gradient (2-3× fewer steps, ~2× cost/step, curvature denoises)
- Early layers: synthetic gradients (near-zero real SNR, any approx equally good)
- Converged layers: freeze entirely

Strategy evolves: early training → mostly local losses/synthetic; late → mostly frozen, few layers with full backprop. **Selective backpropagation:** skip backward for layers with gradient norm < ε for N steps. 50-70% layers skippable late in training → 24-36% total time savings.

**Hessian-vector products** (Pearlmutter 1994): O(N) cost for Hv → per-parameter curvature (principled LR), top eigenvalues (saddle detection, sharpness), K-FAC factors (F ≈ A⊗G, natural gradient F⁻¹g). Periodic, not per-step.

**Adaptive bottlenecks:** effective rank 600 in 4096-dim → insert W_down(4096×600)·W_up(600×4096). ~3.4× cheaper. Dimension from measurement, adapts during training.

**NaN/Inf early kill:** lightweight `isfinite` checks at numerically sensitive points (~1μs). Catch instantly → rollback to previous iteration → skip bad batch. vs PyTorch: silent propagation, user notices 20 minutes later.

---

## L10 — Models

**Growing, pruning, evolving, composing the architecture itself.**

The DAG IS the architecture. Modifying the DAG IS architecture search. Every modification is a verified, rollbackable branch.

**Layer growing:** loss plateau + capacity analysis → insert layer at highest-gradient position → initialize (identity/distillation/random) → branch + verify → recompile.

**Layer pruning:** CKA >0.95 between adjacent layers or near-zero gradient → branch skipping redundant layer → verify → commit. Model SHRINKS as it converges.

**Width mutation:** effective rank 400 consistently → reduce hidden dim to 512 via PCA/SVD projection + adapter projections. Heterogeneous width shaped by data.

**Activation function evolution:** try alternatives per layer (SwiGLU, ReLU, GELU) → measure → per-layer optimal discovered empirically.

**Progressive growing:** start small (4 layers, d=512), grow on plateau, widen when needed, prune when converged. Size trajectory determined by data and loss, not human guess.

**Model composition:** DAG splicing. Vision encoder DAG + adapter + language model DAG = multimodal model. Sub-DAGs retain content_hashes → compiled kernels reused.

**Genetic evolution:** population of model variants → train → select → crossover (DAG splicing) → mutation (DAG branch) → repeat. KernelCache shared across population.

**Live surgery:** remove dead head while serving production → atomic swap → 6% faster, same quality, zero downtime.

---

## L11 — Training

**Hessian, meta-gradients, curriculum, and self-tuning.**

The entire training loop (forward + backward + optimizer) is in the DAG → observable, differentiable, modifiable.

**Meta-gradients:** lr → θ_{t+1} → val_loss. Compute ∂(val_loss)/∂(lr) via one additional backward pass. Same for weight_decay, β₁, β₂, ε. Hyperparameters tune themselves by gradient descent on validation loss. No grid/random/Bayesian search.

**Per-layer LR from curvature:** Hessian diagonal gives optimal lr ∝ 1/H_ii. Hybrid: Hessian for periodic calibration, Adam for step-to-step adaptation.

**K-FAC natural gradient:** F ≈ A⊗G per layer, tractable inverse. Steepest descent in distribution space. 2-3× fewer steps, ~2× cost/step. Activated where SNR is moderate.

**Curriculum learning:** per-sample loss observable → order by difficulty. Try random/hard-first/easy→hard for 100 steps each → keep best → re-evaluate. 20-40% faster convergence.

**Loss function evolution:** add/weight auxiliary losses, regularization terms. Meta-gradients on term weights. **Optimizer evolution:** Adam/AdaFactor/Lion/learned-update-rule as DAG branches → measure → keep best. Logical endpoint: optimizer IS a learned function trained by meta-gradients.

**Automatic mixed precision from measurement:** run each op in FP32 and FP16/BF16/TF32/INT8/FP8, measure per-op difference, pick cheapest precision maintaining quality. Per-model, per-op, per-training-stage. Not a static allow-list.

---

## L12 — Data

**Pipeline absorption, augmentation, and steering.**

Crucible dissolves the boundary between data loading and training.

**Backpressure:** measure GPU idle between iterations → signal DataLoader to prefetch more/less. **GPU-side augmentation:** tensor ops (crop, flip, jitter, blur) moved to GPU as compiled DAG ops. ~500μs CPU → ~5μs GPU. **Curriculum integration:** L11 measures difficulty → L12 reorders data stream.

**Manifold Mixup:** interpolate hidden states at layer K: h_mix = α·h_A + (1-α)·h_B → forward remainder → loss against interpolated label. Layer K chosen by linear probe accuracy. DAG modification at L7.

**Representation steering at inference:** add α × direction_vector to hidden state at optimal layer. No weight changes. Direction discovery automated: difference of means between desired/undesired behavior activations.

**Distribution shift monitoring:** KL divergence between current activations and training reference → trigger continuous learning (L14) or alert.

---

## L13 — Distribution

**Distributed mesh. Multiple nodes, shared state, no master.**

**Keeper mesh:** each Relay runs a Keeper, discovers peers via gossip. No master. Raft for critical state, CRDTs for eventually-consistent metrics. Any Keeper can propose changes.

**Spot-aware:** 30-second eviction → Keeper signals Canopy → mesh reshards to N-1 (redundant copies already exist) → Vigil continues from same step. New instance → Keeper discovers Canopy → loads Cipher → joins.

**Heterogeneous compute:** same Vigil, per-Relay compiled kernels (H100/3090/MI300X/A100 each optimized via L0+L2). Content-addressing handles naturally.

**LOR batch distribution:** micro-batches proportional to measured throughput. H100 gets 3× more than 3090. Both fully utilized. Gradients weighted by actual batch size.

**UCX multi-backend transport:** GPUDirect RDMA (NVIDIA), ROCm-aware RDMA (AMD), host-staged (TPU). Cross-vendor zero-CPU-staging. Not NCCL-locked.

**Adaptive topology:** continuous N×N latency/bandwidth probing → optimal algorithm per collective per message size (ring for bandwidth-bound, tree for latency-bound, recursive halving-doubling for balanced, direct for expert routing). Topology swaps atomically at iteration boundaries. Routes around degraded links.

**RAID-like redundancy (hot Cipher):** configurable overlap α (0=pure FSDP, 0.125=survive 1 failure at 12.5% overhead, 1.0=pure DDP). Redundancy updates pipelined into communication dead time. On Relay failure: ~100ms detection → surviving Relays already have shards → reshard in 2-5s → zero lost compute. Dynamic α: unhealthy Relays get higher neighbor α. Topology-aware placement across failure domains.

**DiLoCo enhancement:**
- Adaptive H from measured inter-island parameter drift
- Heterogeneous islands: different step counts, weighted by actual work
- Selective sync: skip small-delta parameters (60%+ bandwidth savings)
- Compressed pseudo-gradients: top-K + int8 quantization (50-100× reduction)
- Async outer sync: staleness-aware weighting, no barriers
- Hierarchical: NVLink every step / InfiniBand every 5 / WAN every 50, H auto-tuned per level

**5D parallelism auto-tuning:** measure actual per-dimension costs (TP all-gather, PP bubble, DP reduce-scatter, EP all-to-all, CP transfer) → simulate alternatives → try if predicted improvement exceeds threshold → commit or rollback. Configuration evolves during training.

---

## L14 — Lifecycle

**Continuous operation with persistent state.**

**No deployment.** The compiled DAG IS the runtime. Shadow handles work for training and inference. Deploy = copy Cipher to Relay. No export, no conversion, no coverage gaps.

**Continuous learning:** new data → forward (= inference response) → loss → backward → update → DAG branch verification (old weights arm A vs new weights arm B, validate, atomic swap if B ≥ A, discard if B < A). Built-in A/B testing. Instant rollback.

**Catastrophic forgetting prevention:** stable regions (unchanged content_hash, near-zero gradients) → frozen. New learning in new branches. Knowledge accumulates without interference.

**Live model surgery:** detect redundant layer → create pruned branch → verify → atomic swap while serving. Or grow capacity for new patterns. No downtime, no retraining.

**Deterministic reproducibility:** DAG fixes execution order, kernel selection, memory layout, communication topology, Philox RNG. Bit-identical runs. Enables exact reproducibility, regression testing, formal verification.

**Time-travel debugging:** DAG + periodic snapshots → replay to any step → extract any activation → trace any anomaly backward through DFG → root cause. "Why did loss spike at step 12,847?" → NaN at op 312 → gradient explosion → LR warmup ended too aggressively. Git blame for tensors.

**The Cipher (three tiers):**
- **Hot:** other Relays' RAM (from RAID redundancy). Single node failure → zero-cost recovery.
- **Warm:** local NVMe per Relay (1/N FSDP shard). Recovery from reboot: seconds.
- **Cold:** durable storage (S3/GCS). Recovery from total cluster failure: minutes.

Event-sourced: DAG chain (few KB/step) persisted every step, weight snapshots periodic. Recover to step T+500: load snapshot at T, replay 500 deterministically. Self-updating Keepers: download new binary, verify hash, swap atomically.

---

## L15 — Meridian + Observe / Warden

**Operational intelligence. Calibration, observation, and enforcement.**

Meridian = startup calibration (5-15s). Observe = continuous per-iteration
measurement. Warden = bounds-keeping enforcement around scheduling, hot-region
residency, quarantine, and hardening policy.

**Meridian (startup):**
- GPU profiling: GEMM→actual TFLOPS, streaming copy→HBM/PCIe BW, NVML→power/temp/ECC/memory
- Network probing: N×N latency/bandwidth matrix, topology detection
- Per-vendor calibration microbenchmarks populate `TargetCaps` + `OpcodeLatencyTable`; Mimic's MAP-Elites search warm-starts from Cipher-persisted archives for the measured hardware
- Discrete-search joint 5D partition optimization (FORGE.md §25.6): TP×DP×PP×EP×CP factorization + schedule + bucket size + per-link weight assignment, minimizing predicted step time from `CollectiveBenchmarks` + `mimic::fast_cost` + per-link congestion telemetry. Bounded branch-and-bound over the calibrated cost surface; no external SMT solver.
- Output: complete device-specific kernel set + MeridianConfig. Re-probes on topology change.

**Observe (continuous):**
- Digital twin: DAG + Mimic kernel predictions + Meridian corrections → iteration prediction (±5-10%)
- Per-kernel bottleneck classification: COMPUTE/MEMORY_BW/COMMUNICATION/BUBBLE/IMBALANCE
- Predicted vs actual monitoring. >10% drift → diagnose → trigger Meridian recalibration
- Recommendations ranked by expected_speedup × confidence, tagged auto-hot/auto-cold/manual
- Model intelligence (periodic): Hessian spectrum (Lanczos), gradient health, effective rank (randomized SVD), CKA layer redundancy, convergence prediction, Chinchilla scaling laws

**Warden (enforcement):**
- Deadline and scheduler policy for hot/warm/cold Crucible threads.
- Hot memory region registration and hardening posture applied by Keeper or bench harnesses.
- Quarantine and lifecycle bounds for degraded Relays / Cogs.
- Warden does not own transport congestion control or observation metrics; those live in `cntp/`, `topology/`, and `observe/`.

---

## L16 — Ecosystem

**Cross-run learning, computation genome, federated intelligence.**

**Computation genome:** shared KernelCache. Content-addressing means different models with same sub-computations hit the same kernels. Every training run enriches the cache. Network effects: value grows superlinearly with contributors. Docker Hub for GPU computation.

**Federated learning:** DiLoCo + differential privacy. Sites train locally, send noised pseudo-gradients (sensitivity bounded by known gradient norms). No raw data/gradients leave sites. Auditable via Merkle trail.

**Cross-Vigil transfer:** import DAG subgraphs between Vigils. Same content_hashes → zero compilation. Pre-trained weights load into imported regions. Components become reusable libraries — not just weights but self-describing computation fragments.

**Model marketplace:** content-addressed DAG fragments + KernelCache + verified quality metrics. Download, splice, verify, commit. Architectures from best-in-class components discovered ecosystem-wide.

**Hardware co-design:** aggregated KernelCache reveals real workload patterns (shape distributions, sparsity patterns, bottleneck frequencies). Feed to hardware designers → next-gen silicon optimized for actual workloads → per-vendor Mimic backend recalibrates + re-runs MAP-Elites for the new silicon → new data → co-evolution.

**What Crucible is not:** not intelligent, not AGI. A matmul is a matmul. It observes, compiles, adapts, distributes, heals, persists, evolves — mechanically, from measurements. The model determines the quality ceiling. Crucible removes infrastructure overhead so the model can reach its potential.

---

## Development Plan

**Phase 1: Foundation (DONE — 9.5K lines and 24 tests at the end of the phase, built then with Clang 22 and GCC 15. The tree builds only with GCC 16 at this time, §I)**

L4 Operations: TraceRing SPSC, MetaLog, recording pipeline. L6 Graphs: TraceGraph CSR. L7 Merkle DAG: RegionNode, BranchNode, content/merkle hashing. L3 Memory: MemoryPlan packing, PoolAllocator. L4/L7 Compiled Tier 1: ReplayEngine, CrucibleContext, dispatch_op, divergence recovery. L2 Kernels: CKernel 146-op taxonomy. L14: Serialize/Deserialize, Cipher. L0 partial: Met(X) effect rows + cap tags (`foundation/effects/Effect.h`, which defines `Alloc / IO / Block` and `Bg / Init / Test`, `foundation/effects/Computation.h`, `foundation/effects/Row.h`), Reflect.h (reflect_hash). Vessel: PyTorch adapter.

**Phase 2a: Safety Foundation (IN FLIGHT)**

Goal: complete the L0 structural-guarantee layer — axioms, safety wrappers, session types, CSL permissions.

- **Safety wrappers** in `include/fixy/` and `include/foundation/permissions/` — Linear, Refined, Tagged, Secret, Permission, SessionHandle, ScopedView, Machine, Monotonic, AppendOnly, WriteOnceNonNull, and the `fixy::ct` constant-time primitives. Most of them cost nothing at run time (`sizeof(Wrapper<T>) == sizeof(T)`). §L0 gives the storage regime of each graded wrapper.
- **Session-type stack** in `include/fixy/session/` (36 headers, namespace `fixy::session`). It holds Honda 1998 binary types and HYC 2008 MPST with projection (`Global.h`, `Projection.h`). It holds Gay-Hole 2005 subtyping and an asynchronous fragment with a stated channel capacity (`Subtype.h`). It also holds liveness (`Liveness.h`), BSYZ22/BHYZ23 crash-stop (`Crash.h`, `CrashTransport.h`) and crash-stop association (`CrashAssociation.h`). The CSL × session layer is the `PS` parameter of `SessionHandle` (`Handle.h`). `utils/assay/oracle` tests the session relations against published mechanisations (Tirore-Bengtson-Carbone ITP 2023 and ECOOP 2025, PMY25), and `test/session_oracle/golden.csv` pins the answers.
- **CSL permissions** (misc/THREADING.md) — `Permission<Tag, Brand>`, `SharedPermission` + `SharedPermissionPool`, `mint_permission_fork` (CSL parallel rule as RAII fork-join), and the cache-tier rule of `fixy/concurrent/ParallelismRule.h` (L1/L2 → sequential, L3/DRAM → parallel).
- **Production refactors**: Vigil → Machine + Session, TraceRing → PermissionedSpscChannel, KernelCache → SwmrSession + ContentAddressed, Cipher tiers → Delegate + Tagged, CNTP layers → Session over Session. ~70 tracked tasks in the backlog.
- **`verify` preset (internal small SMT — deferred)** reserved for residual integer-arithmetic proof obligations only — scope matches TVM Analyzer PR #1367: bounds, divisibility, modular. No external solver dependency. Interim mode: contract enforcement only. Not a kernel-optimality engine.

**Phase 2b: Forge + Mimic Core (IN PARALLEL)**

Goal: vendor-agnostic optimizer + per-vendor backend framework per FORGE.md / MIMIC.md. No dependency on 2a; the two phases proceed in parallel.

- **IR002 scaffolding** (FORGE.md §18): `KernelGraph`, `KernelNode`, `NumericalRecipe` (interned), `TileSpec`, per-kind attrs pools, `ExecutionPlan`, PatchPoint taxonomy (8 kinds), ChainEdge semaphore pool. Of these, only `NumericalRecipe` exists at this time.
- **Recipe registry** (FORGE.md §20) — a compiled table in `include/crucible/RecipeRegistry.h`. It holds eight starter recipes, and the registry interns them into a `RecipePool`. Each recipe has one of four determinism tiers (UNORDERED / ORDERED / BITEXACT_TC / BITEXACT_STRICT). A `native_on` bitmap per chip and a `tc_shape_constraint` for BITEXACT_TC recipes are planned, and no field holds them at this time.
- **Forge 12-phase pipeline** (FORGE.md §5): INGEST → ANALYZE → REWRITE → FUSE → LOWER_TO_KERNELS → TILE → MEMPLAN → COMPILE → SCHEDULE → EMIT → DISTRIBUTE → VALIDATE. Hard wall-clock budgets per phase. No phase runs at this time.
- **Mimic CPU reference backend first** (correctness oracle): x86_64 AVX512 / aarch64 NEON, scalar-FMA BITEXACT_STRICT always, every higher-tier recipe validated pairwise against CPU output.
- **Mimic NVIDIA backend** (M2-M9 of MIMIC.md build plan): IR003NV + SASS emitter + three-tier simulator + MAP-Elites + CUPTI calibration harness + runtime library (direct `/dev/nvidia*` ioctls, no libcuda) + collective library (CNTP, no NCCL).
- **Mimic AMD / TPU / Trainium backends** follow the same template (one self-contained subsystem per vendor).

**Phase 3: Meridian + Observe / Warden**

Goal: hardware calibration, continuous observation, and enforcement as separate
cooperating surfaces.

- GPU profiling + network probing at startup. Discrete-search joint 5D partition optimization (FORGE.md §25.6) picks topology from calibrated `CollectiveBenchmarks` + `mimic::fast_cost`. Per-link congestion telemetry (TX/RX bytes, drop rate, queue depth, sysctl-derived effective capacity) feeds into the cost surface so decisions adapt to heterogeneous-NIC fleets and live load.
- Digital twin: DAG + Mimic kernel predictions + calibration corrections → iteration prediction (±5-10%).
- Continuous monitoring, bottleneck diagnosis, recommendations engine. Observe drift detection triggers per-vendor Mimic recalibration when P95 residual > 10% for 100+ samples. Warden applies the bounded scheduling, residency, and quarantine posture the Keeper chooses.
- Model intelligence: Hessian spectrum, gradient health, effective rank, CKA, scaling laws.

**Phase 4: Compiled Tier 2-3**

Goal: shadow-handle dispatch and pushbuffer replay — push the foreground past
recording into a model where the user-visible work per op is just metadata.

- Shadow handles: a shadow TensorImpl with `DispatchKey::Crucible` and with metadata that points into PoolAllocator.
- Batched kernel launch: accumulate MAP-Elites-selected kernels, one doorbell write per ExecutionPlan.
- Pushbuffer + PatchPoint + ChainEdge replay: plan composition per CRUCIBLE.md §11.9 and FORGE.md §J.6.

**Phase 5: Keeper + Canopy + Cipher**

Goal: distributed, self-healing, persistent, cross-run-shareable.

- Keeper daemon: systemd service, health monitoring, self-updating. Executes the runtime observer's advice.
- Canopy mesh: SWIM gossip + Raft-scoped consensus, peer discovery. No master.
- Cipher: hot tier (RAID redundancy), warm tier (NVMe), cold tier (S3/GCS). Event-sourced. Three-level KernelCache: L1 IR002 snapshot federation-shareable cross-vendor; L2 IR003\* snapshot cross-chip within vendor family; L3 compiled bytes per-chip. **Federation cache-key portability:** the federation key of a computation (`cipher/ComputationCacheFederation.h`) hashes the toolchain tag and then the numbered image of the function, the canonical row and each argument type, so it reads declared numbers and no name. A key over a type that peers share is `federation_key_with_toolchain<T>()` of `fixy/FederatedNumbers.h`, the toolchain tag and the numbered id of the federated form of `T`. The toolchain tag keeps two toolchains in two slots, because the body of an entry is code that one compiler made. The in-process keys (`cipher/ComputationCache.h`, the row hash of `foundation/diag/RowHash.h`) fold reflected names, and they never leave the process. `utils/tools/dump_row_hashes.cpp` and its committed golden are the cross-build witness of the row hash.
- TrainingCheckpoints (weights, optimizer, data cursor, seed, step_idx, fleet UUIDs at checkpoint) survive reincarnation. Hardware-specific kernels recompiled by Mimic on new hardware using the warm-started Cipher archive.

**Phase 6: L8-L12 Intelligence**

Goal: model-aware optimizations, guided by runtime observation, validated by cross-vendor CI.

- L8: Token merging, early exit, adaptive patching.
- L9: Attention head classification, local losses, per-layer gradient strategy.
- L10: Layer growing/pruning, width mutation, architecture evolution.
- L11: Meta-gradients, per-layer LR from curvature, optimizer evolution.
- L12: Curriculum learning, manifold mixup, pipeline absorption.
- All optimizations are DAG branches (L7). Forge Phase L + runtime observation measure improvement; the Keeper activates via atomic swap only if (a) the branch compiles cleanly through Forge + Mimic, (b) cross-vendor CI tolerance holds for the branch's recipe tier, and (c) the runtime observer's predicted improvement > threshold.

---

Contracts discipline the code. Safety wrappers carry invariants in the type system. Measurement — MAP-Elites + calibrated simulators + cross-vendor CI — replaces proof as the correctness-witnessing mechanism. Meridian maps hardware. Observe measures runtime reality. Warden enforces bounded operating posture. The Keeper acts on calibrated-optimal decisions. The Vigil thinks within typed-safe infrastructure. The Cipher remembers — the compiled kernels, the MAP-Elites archives, the calibration data, the TrainingCheckpoints. When the last Relay dies, the Cipher carries the model and everything needed to re-materialize it on whatever silicon comes next.

---

## The Layers (17 layers, L0–L16)

```
L16  Ecosystem        computation genome, federated learning, hardware co-design
L15  Meridian + Observe/Warden calibration, runtime observation, policy enforcement
─────────────────────────────────────────────────────────────────────────────
L14  Lifecycle        Cipher persistence, reincarnation, deterministic replay
L13  Distribution     Canopy, Relays, no master, RAID, DiLoCo, 5D parallelism
L12  Data             pipeline absorption, curriculum, latent augmentation
L11  Training         meta-gradients, Hessian, K-FAC, curriculum, optimizer evolution
L10  Models           growing, pruning, width mutation, composition, live surgery
L9   Layers           attention replacement, local losses, per-layer gradient strategy
L8   Tokens           merging, early exit, adaptive patching, per-token precision
─────────────────────────────────────────────────────────────────────────────
L7   Merkle DAG       specification, branches, guards, LoopNodes, atomic swaps
L6   Graphs           CSR property graph, DFG/alias edges, deterministic order
L5   Tensors          shadow handles, TensorMeta, latent space observation, provenance
L4   Operations       Vessel dispatch interception, recording, event sourcing, divergence
L3   Memory           tested allocators (jemalloc CPU, CUDA pool), static plans, OOM structurally impossible
L2   Kernels          Forge+Mimic MAP-Elites search, calibrated simulators, cross-vendor CI, KernelCache, Philox
L1   Hardware         Relays, hardware profiling, multi-vendor, health → Keeper
─────────────────────────────────────────────────────────────────────────────
L0   Safety           8 axioms + contracts + CSL permissions + session types + fixy/*.h wrappers
```

Safety disciplines the code. Meridian maps. runtime observation sees. Vessel intercepts. Keeper serves. Vigil thinks. Cipher remembers. Canopy protects. Relay executes.



# Crucible Code Guide

*The canonical reference for writing Crucible code. Every rule has a cost-of-violation, a compiler-enforcement mechanism, and a discipline fallback. Nothing is style; everything is measured.*

Design intent: **the lowest foreground recording and shadow-dispatch latency the hardware allows, zero UB, bit-identical across hardware under BITEXACT recipes**. We do not promise specific nanosecond numbers — those depend on workload, system load, cache state, NUMA topology, and contention; they are reported by the bench suite, not guaranteed by the docs. Every rule below serves those structural intents.

---

## I. Toolchain

| Preset    | Compiler              | Role                                          |
|-----------|-----------------------|-----------------------------------------------|
| `default` | GCC 16.2.1 (patched)  | Primary dev. Debug. Contracts + reflection.   |
| `release` | GCC 16.2.1 (patched)  | Production. `-O3 -march=native -DNDEBUG -g`, contracts `observe`. §V tells why the level is `-O3` |
| `bench`   | GCC 16.2.1 (patched)  | Release + `CRUCIBLE_BENCH=ON`                 |
| `tsan`    | GCC 16.2.1 (patched)  | ThreadSanitizer (mutually exclusive with ASan)|
| `verify`  | GCC 16.2.1 (patched)  | Release code with no `NDEBUG` and contracts `enforce` (§V). The internal small-SMT verification suite is deferred, and no external solver is used |

`cmake/Toolchain-gcc16.cmake` finds the patched compiler `g++-16p`. `python3 utils/bin/setup gcc PREFIX` (`utils/assay/setup/gcc.py`) builds it from the GCC 16.2.1 commit of the pin `gcc` of `utils/pins.txt` and the five patches in `utils/toolchain/gcc/patches/`. With `--target aarch64-linux-gnu`, the same command builds a cross compiler for aarch64 from the same commit and patches. It unpacks the binutils, the C library and the libbpf headers for aarch64 from the archives of three pins of `utils/pins.txt`. The parse build of §XXII "The ratchet" uses that compiler. The fourth patch gives a plugin six events of the C++ front end: an explicit instantiation, a `sizeof` or an `alignof` before the fold, the use of a name, a using form, the member of a member access, and a reflection or a splice. The front end gives each event before it folds a constant. A plugin then gets facts that the semantic tree does not keep. With no plugin that reads an event, the cost of the event is in the noise. The rule `proof-routes` of the quarantine plugin reads the first two events. The fifth patch gives a plugin two more events of the C++ front end. The first gives an initializer before the front end replaces it with its folded value, and the tree that replaces it. The second gives the target of a trivial assignment of an empty class, which the tree does not keep. The rule `must-consume` of the quarantine plugin reads the two events (`utils/tools/quarantine/linear.cpp`). `cmake/PatchedGccProbe.cmake` refuses a compiler that does not have each of the five patches. The `libstdc++ 16.0.1 status` notes in §IV are probes of libstdc++ 16.0.1, and this guide does not repeat each probe for 16.2.1. Each link of the tree runs the linker mold 3.0.0 of the pin `mold` of `utils/pins.txt`, and not the GNU ld of the binutils of the host (`cmake/Linker.cmake`, §V "Common (every build)").

`utils/pins.txt` (the pin table) gives the version and the SHA256 of each tool that the tree downloads, and the base commit of the patched GCC. `assay.core.pins` reads it. The rows `cmake` of the pin table pin one version of CMake and ctest. No other file gives that version. `python3 utils/bin/setup install cmake` builds them from the release source with the patches of `utils/toolchain/cmake/patches/`, and the head of each patch gives its cause. A CMake with no patch gives the same version, so the install writes a stamp that names each patch. The configure step rejects a CMake of another version, and it warns about a CMake with no such stamp, which gives the same result (`cmake/CMakePin.cmake`). Each message gives the command of the pinned CMake. The masters `loop` and `guard` put the pinned CMake first into `PATH` of their own process (`utils/assay/setup/cmake_facts.py`). The rows `mold` pin one version of the linker mold for each platform. The configure step stops when the install module gives no mold of that version, or when its `ld.mold` gives a different version (`cmake/Linker.cmake`). Its message gives the install command too. The mold 2.40.4 of Fedora 44 cannot read the linker script `libatomic_asneeded.so` of GCC 16. For that reason, the tree pins its own mold. The rule `tool-pins` (the test `guard_tool_pins`, `utils/assay/guard/engines/buildsys/tool_pins.py`) holds each row of the pin table to its check (`utils/assay/setup/pins.py`), and `setup check` calls the same function. It rejects a ctest of another version or with no such stamp that runs the tests. It rejects such a cmake, such a ctest and a C++ compiler of another version in the CMake cache of the build. `python3 utils/bin/setup install` (`utils/assay/setup/install.py`) installs each pinned tool into the shared cache, and it refuses a download whose SHA256 is not the pinned SHA256. Each CI job that configures or tests installs the pinned CMake with `python3 utils/bin/setup install cmake`, and each CI job that configures installs the pinned mold with `python3 utils/bin/setup install mold`. `CMakeCache.txt` of a build directory names its cmake and its ctest (`CMAKE_COMMAND`, `CMAKE_CTEST_COMMAND`). A script that operates on a build directory runs those two programs, and no cmake or ctest of `PATH`. A self-test with no build directory runs the program of `PATH` only when that program gives the pinned version.

On x86_64, the preset `default` also needs the library of sail-x86, a formal model of x86-64 (the pins `sail-x86`, `sail` and `gmp`). `python3 utils/bin/setup sail-x86 PREFIX` (`utils/assay/setup/sail_x86.py`) builds it one time from the pinned commit, and the build takes approximately 35 minutes on one CPU. The configure step stops when the install is missing or does not meet the pins (`cmake/SailX86.cmake`), and its message gives the command with the prefix. Only the test of the order of the kernels links the library (`test/order_proof/`). The product links none of it.

**GCC 16 is the only supported compiler.** Crucible's safety axioms structurally depend on features that exist only there:

- **Contracts (P2900R14)** — the InitSafe / NullSafe / TypeSafe / MemSafe enforcement mechanism. GCC 16 exclusive.
- **Erroneous behavior for uninit reads (P2795R5)** — InitSafe ceiling. GCC 16 exclusive.
- **Reflection (P2996R13)** — auto-generated hashing and serialization. GCC 16 exclusive.
- **Expansion statements `template for` (P1306R5)** — reflection iteration. GCC 16 exclusive.
- **`constexpr` exceptions (P3068R5)** — compile-time IR verifier. GCC 16 exclusive.
- **Partial program correctness (P1494R5)** — contract violation without UB. GCC 16 exclusive.

GCC 15 cannot compile the codebase. Clang 22 cannot compile the codebase. No fallback exists, and none is pursued — the axioms are load-bearing and non-negotiable.

```bash
cmake --preset default && cmake --build --preset default && ctest --preset default
# For release perf:
cmake --preset release && cmake --build --preset release
# For race detection:
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan
```

When GCC 17 ships, re-evaluate. When Clang eventually ships contracts + reflection + P2795R5, it joins as a parity compiler. Until then: GCC 16 only.

---

## II. The Eight Safety Axioms

Every edit checks all eight. No exceptions. No "fix it later." The axiom violated most recently is the one most likely to be violated next.

### 1. InitSafe — `read(v) ⇒ initialized(v)`

**Cost of violation:** undefined behavior, heisenbug, info leak.

**Compiler enforcement:** P2795R5 erroneous behavior + `-ftrivial-auto-var-init=zero` + `-Werror=uninitialized` + `-Wanalyzer-use-of-uninitialized-value` + the rule `open-field`.

**The rule `open-field`.** The quarantine plugin refuses a field that can keep a byte with no value (`utils/tools/quarantine/initializer.cpp`). The type of such a field is a scalar, or a class with such a field. The field has no initializer. No user wrote the default constructor of its class, or a constructor does not name the field before its body. The plugin judges a template for each instance. It also refuses a local such as `Header header;` of a class with such a field, because a class of a C header can hold no initializer. It refuses a local such as `int value;` too, because GCC does not see a read of it on each path. A field whose type gives each byte a value needs no initializer: a reference, an empty class, and a class whose constructor does so. Each finding is an error in each build, and a region covers it only by the name of the kind. The rule does not judge a padding byte, the second half of this axiom, and it does not judge a union or raw memory.

**Discipline:**
- A field that can keep a byte with no value has one of three forms: `must_be_given` or a constructor that takes the value, `const`, and a first value. The header `include/foundation/core/MustBeGiven.h` tells what each one refuses and when each one is right.
- A local that each case of a switch fills takes no first value, because `= 0` hides a case that forgets it. Return the value from each case of a function of its own, and GCC refuses a case with no return (`compute_own_hash` of `include/crucible/MerkleDag.h`).
- Padding is explicit: `uint8_t pad[N]{};` never bare arrays.
- Stack aggregates: `RegionNode r{};` always, never `RegionNode r;`.
- C arrays of strong IDs: default ctor of the strong ID initializes (e.g. `MetaIndex::none()` → `UINT64_MAX`).
- `memset` only as fast-path zeroing AFTER NSDMI already documents zero semantics.

```cpp
// ✓ CORRECT
struct TensorSlot {
  uint64_t    offset_bytes = 0;
  SlotId      slot_id;                          // default ctor = UINT32_MAX
  ScalarType  dtype        = ScalarType::Undefined;
  uint8_t     pad[3]{};                         // zero-init padding
};

// ✗ WRONG — reading `offset_bytes` before assignment reads zero by accident,
//           not by guarantee. Replace with NSDMI.
struct TensorSlot {
  uint64_t    offset_bytes;
  SlotId      slot_id;
  ScalarType  dtype;
  uint8_t     pad[3];
};
```

### 2. TypeSafe — `(⊢ e : T) ⇒ eval(e) : T`

**Cost of violation:** silent parameter swap, implicit conversion bug, type confusion.

**Compiler enforcement:** `-Werror=conversion -Werror=sign-conversion -Werror=arith-conversion -Werror=enum-conversion -Werror=old-style-cast`, plus the rule `artifact-symbols` (`utils/assay/guard/engines/elf/artifact_symbols.py`), which holds the no-RTTI property on the artifact.

**Discipline:**
- Every semantic value is a strong type. No raw `uint32_t` for anything with meaning.
- IDs: `OpIndex`, `SlotId`, `NodeId`, `MetaIndex`, `KernelId` (all `CRUCIBLE_STRONG_ID(Name, Word)` → `explicit(Word)`, `.raw()`, `.none()`, `<=>`, no arithmetic). `MetaIndex` has a `uint64_t` word: it counts metadata records, and 32 bits wrap in hours. Each other ID has a `uint32_t` word.
- Hashes: `SchemaHash`, `ShapeHash`, `ContentHash` (all `CRUCIBLE_STRONG_HASH(Name)`).
- Enums: `enum class` with explicit underlying type. Convert via `std::to_underlying()` only.
- Bit reinterpretation: `std::bit_cast<T>()` only, with the limits of §IV. `reinterpret_cast` is BANNED.
- Arithmetic: `saturating_add` / `saturating_sub` / `saturating_mul` of the Scalar family (`include/foundation/core/Arithmetic.h`, `fixy::` through `fixy/Core.h`) for all size/offset math.
- Casts: C-style cast is a compile error. `const_cast` is BANNED.

```cpp
// ✓ CORRECT — silent parameter swap impossible
void connect(OpIndex src, OpIndex dst, SlotId slot);

// ✗ WRONG — caller can swap src/dst/slot silently
void connect(uint32_t src, uint32_t dst, uint32_t slot);
```

### 3. NullSafe — `deref(v) ⇒ v ≠ null`

**Cost of violation:** crash (best case) or silent wrong answer.

**Compiler enforcement:** `-Werror=null-dereference -Werror=nonnull -Werror=nonnull-compare -Wanalyzer-null-dereference -Wanalyzer-possible-null-dereference`, `CRUCIBLE_PRE(p != nullptr)` on all pointer params.

**Discipline:**
- `[[nodiscard]]` on every query returning bool or pointer.
- `(ptr, count)` pairs → a `fixy::View<T>` accessor. A default `View<T>` is a valid empty view.
- `alloc_array<T>(0)` returns `nullptr` AND sets count to 0 — both must agree.
- Iterate via the View, never raw `(ptr, count)` loop.
- OOM → `std::abort()`. Crucible never runs on systems where OOM is recoverable.

```cpp
// ✓ CORRECT: inputs_ is a fixy::HeapArray<TensorMeta> that the object owns
[[nodiscard]] fixy::View<const TensorMeta> input_view() const {
    return inputs_.view();
}

// Boundary function: contract-enforce non-null
void process(const TraceEntry* entry) {
    CRUCIBLE_PRE(entry != nullptr);
    // body can assume entry is non-null
}
```

### 4. MemSafe — `free(v) ⇒ ¬live(v)`

**Cost of violation:** use-after-free, double-free, memory corruption, RCE.

**Compiler enforcement:** `-fsanitize=address` in debug, `-Werror=use-after-free=3 -Werror=free-nonheap-object -Werror=dangling-pointer=2 -Werror=mismatched-new-delete -Wanalyzer-use-after-free -Wanalyzer-double-free`. No code of the tree throws through `__cxa_throw`. A container or a view of the standard library can throw inside libstdc++, and §XII tells how the rule `artifact-symbols` holds each such path on the artifact.

**Discipline:**
- Graph and DAG memory lives in a `BumpArena` (bump pointer, ~2 ns alloc, no fragmentation, no UAF) or in the buffers of a region. Only the end of an epoch of `with_epoch` ends the bytes of an arena before the arena ends (`include/foundation/core/BumpArena.h`).
- No `new` / `delete`. No `malloc` / `free` on hot path.
- No `std::shared_ptr`. No `std::unique_ptr` in new code outside the base: one owned object is a `fixy::Box<T>` from `mint_box`, and an owned buffer is a `fixy::HeapArray<T>` (the table of base types in CLAUDE.md section 3).
- `= delete("reason")` on copy and move of non-value types. WITH a reason string.
- `static_assert(sizeof(T) == N)` on layout-critical structs.
- `BumpArena` builds each element with its constructor, through `make` and `array`. A lifetime start over bytes uses `foundation::lifetime::start_as_array` (`include/foundation/core/Array.h`), which refuses a proof type and gives a View — NOT `reinterpret_cast`. The rule `owners` refuses `std::start_lifetime_as` outside `include/foundation/Lifetime.h`.

```cpp
// ✓ CORRECT (include/foundation/core/BumpArena.h, in short)
class BumpArena final {
    BumpArena(BumpArena const&) = delete("a BumpArena owns its blocks alone: a copy would free them two times");
    BumpArena(BumpArena&&) = delete("an epoch of a BumpArena names the arena: build a new arena instead");

    template <class T, ..., class Marker, class... Args>
        requires(... && CanMakeInArena<T, Marker, Args...>)
    [[nodiscard]] Ref<T, Fresh> make(Marker /*allocation*/, Args&&... args) & noexcept {
        T* const object = ::new(bump_(sizeof(T), alignof(T))) T(static_cast<Args&&>(args)...);  // the constructor starts the lifetime
        return ArenaRefDoor::lend_<Fresh>(*object);  // the door of the arena, whose friends are the arenas
    }
};
```

### 5. BorrowSafe — no aliased mutation

**Cost of violation:** data race, torn read, spooky action at a distance.

**Compiler enforcement:** limited in C++ (no borrow checker). Discipline-enforced with review + `-fsanitize=thread` in CI.

**Discipline:**
- SPSC = one writer, one reader, per ring buffer. Never multi-producer without explicit atomic sync.
- Document ownership in a comment at the struct level: "owned by fg thread", "owned by bg thread", "SPSC via acquire/release".
- No shared mutable state except through atomics.
- `BumpArena` gives out a `Ref` from `make` and a `View` from `array` — once given, the arena's bump cursor is opaque to the holder; no one else can reference that region.

### 6. ThreadSafe — acquire/release only

**Cost of violation:** reordered writes, lost wakeups, ARM-specific heisenbugs that don't repro on x86.

**Compiler enforcement:** `-fsanitize=thread` catches races. Discipline for ordering.

**Discipline:**
- Foreground owns TraceRing head + MetaLog head.
- Background owns TraceRing tail + MetaLog tail.
- Cross-thread signals: atomic acquire/release ONLY. Never `memory_order_relaxed`.
- `compare_exchange_strong` with `acq_rel` on RMW.
- Spin on atomic load with `CRUCIBLE_SPIN_PAUSE` (→ `__builtin_ia32_pause()`, the PAUSE that `_mm_pause` wraps, on x86, `yield` on ARM).
- BANNED on hot path: `sleep_for`, `yield`, `futex`, `eventfd`, `condition_variable`, `atomic::wait/notify`, any timeout.

```cpp
// ✓ CORRECT
producer.store(new_head, std::memory_order_release);

while (consumer.load(std::memory_order_acquire) != expected) {
    CRUCIBLE_SPIN_PAUSE;  // 10-40 ns via MESI cache-line invalidation
}

head.compare_exchange_strong(exp, des, std::memory_order_acq_rel);
```

Relaxed = ARM reordering = race. On x86 it's the same MOV as acquire/release — the cost of always using acquire/release is zero on our target platforms, and the safety is real.

### 7. LeakSafe — bounded resource lifetime

**Cost of violation:** DoS over time, process growth, gradual degradation.

**Compiler enforcement:** `-fsanitize=leak` (integrated into ASan on Linux), `-Wanalyzer-malloc-leak -Wanalyzer-fd-leak`.

**Discipline:**
- An arena frees its bytes all together, at the end of an epoch or at the end of the arena, and it frees no single object. The publish stage frees the buffers of a published region when the region has no holder (`src/BackgroundThread.cpp`).
- `fixy::Box<T>` from `mint_box` for long-lived owned buffers (TraceRing, MetaLog).
- `bg_` thread member declared LAST in containing struct — destroyed first, joins before other members die.
- No Rc cycles (we don't use Rc anyway).
- The Cipher (`include/crucible/Cipher.h`) is a content-addressed object store in one local directory, and it deletes no stored object. Only its in-process cache of object bytes has a limit: at most 64 entries and 8 MB. When the cache is full, it removes the entry that was used least recently. Three tiers with their own eviction are planned: hot (LRU), warm (by age) and cold (an S3 lifecycle policy).

### 8. DetSafe — `same(inputs) ⇒ same(outputs)`

**Cost of violation:** replay breaks, bit-exactness CI reddens, cross-vendor equivalence lost.

**Compiler enforcement:** no `-ffast-math` family. `cmake/FpStrict.cmake` gives each target `-ffp-contract=off`, so GCC contracts no multiply and add into an FMA (§V). The recipe pins FTZ.

**Discipline:**
- DAG fixes execution order (topological sort with hash-based tiebreak).
- Memory plan fixes addresses (pool_base + offset, content-addressed).
- Philox4x32 RNG: counter-based, platform-independent. Zero RNG state anywhere.
- KernelCache keyed on `(content_hash, row_hash)` (`include/crucible/KernelCache.h`).
- Reduction topology (planned): a pinned binary tree sorted by UUID for BITEXACT recipes. No reduction code exists at this time, because no compute backend exists.
- No hash-table iteration order dependencies. Sort keys before iterating.
- No pointer-based ordering. Events have `(cycle, kind, sequence_number)`.

---

## III. C++26 Language Features — Opt Matrix

At the end of the migration, the families of §XXII replace each row of these tables that names a std type or a std function. A quarantined file uses only the std names of the admitted list (§XXII).

### Opt IN

| Feature | Paper | Usage |
|---|---|---|
| Contracts (`contract_assert`, through `CRUCIBLE_PRE`/`CRUCIBLE_POST`) | P2900R14 | Every boundary function. Debug `enforce`, Release `observe`. Only a TU that takes `CRUCIBLE_CONTRACT_IGNORE_OPTIONS` changes to `ignore` (§XII names each one). A `pre` or `post` specifier on a declaration is a compile error in each build (§XII) |
| Erroneous behavior for uninit reads | P2795R5 | Foundation of InitSafe axiom |
| Partial program correctness | P1494R5 | Contract violation = `std::terminate`, not UB |
| Trivial infinite loops not UB | P2809R3 | Closes LLVM `while(1){}` → unreachable optimization |
| Remove UB from lexing | P2621R2 (DR) | Lexer no longer has UB corners; applied retroactively by GCC |
| Preprocessing never undefined | P2843R3 | Preprocessor UB corners removed |
| On the ignorability of standard attributes | P2552R3 (DR) | Clarified attribute ignorability — predictable behavior |
| Disallow returning ref to temporary | P2748R5 | Compile error for dangling ref |
| Deleting ptr-to-incomplete ill-formed | P3144R2 | Compile error for silent UB |
| Reflection | P2996R13 | `fixy::hash` and the other folds of the Protocol family, auto-serializers (`-freflection`) |
| Annotations for reflection | P3394R4 | Tag fields for custom codegen |
| Splicing a base class subobject | P3293R3 | Reflect across hierarchy |
| Function parameter reflection | P3096R12 | Auto-generate dispatch from schema |
| `define_static_{string,object,array}` | P3491R3 | `define_static_array` makes the result of a reflection query a static array, and a `template for` can read each element of it (`fixy/Collision.h`, `foundation/algebra/lattices/ChainLattice.h`). `define_static_string` makes a text of a constant evaluation static (`fixy/Reject.h`). The tree does not use `define_static_object` |
| Error handling in reflection | P3560R2 | Structured compile-time errors |
| Expansion statements (`template for`) | P1306R5 | Iterate reflected members without macros |
| `constexpr` exceptions | P3068R5 | IR verifier throws at compile time, zero runtime cost |
| `constexpr` structured bindings | P2686R4 | constexpr ergonomics |
| `constexpr` placement new | P2747R2 | Constexpr arena patterns |
| `constexpr` cast from void* | P2738R1 | Constexpr helpers |
| Pack indexing `Ts...[N]` | P2662R3 | Variadic template access |
| Structured bindings introduce pack | P1061R10 | Clean `auto [first, ...rest] = tup;` |
| Attributes for structured bindings | P0609R3 | `[[maybe_unused]]` per binding |
| Placeholder variable `_` | P2169R4 | Explicit discard |
| User-generated static_assert messages | P2741R3 | Better compile errors |
| `= delete("reason")` | P2573R2 | Every banned copy/move |
| Structured binding decl as condition | P0963R3 | `if (auto [iter, ok] = map.insert(x))` — skip trailing `;ok` |
| Variadic friends | P2893R3 | Tagged-newtype friend families across template packs |

### Opt IN — from C++23

| Feature | Paper | Usage |
|---|---|---|
| Explicit lifetime management | P2590R2 | `foundation::lifetime::start_as_array` (`include/foundation/core/Array.h`) starts the lifetime of objects over bytes and gives them as a View. It refuses a type that holds a proof type or a reference, through the concept of `include/foundation/Lifetime.h`. The rule `owners` refuses `std::start_lifetime_as` and `std::start_lifetime_as_array` outside `include/foundation/Lifetime.h` |
| Deducing `this` | P0847R7 | CRTP without CRTP boilerplate |
| Portable assumptions (`[[assume]]`) | P1774R8 | Compile-time invariants to optimizer |
| `static operator()` | P1169R4 | Stateless callable with no `this` |
| Relaxed `constexpr` restrictions | P2448R2 | More compile-time opportunities |
| `if consteval` | P1938R3 | Switch behavior when compile-time vs runtime |
| `consteval` propagates up | P2564R3 | Cleaner consteval chains |
| `#embed` | P1967R14 | Embed binary blobs at compile time |

### Opt OUT

| Feature | Ban via | Reason |
|---|---|---|
| Exceptions | `-fno-exceptions`, and the rule `artifact-symbols` | Each C++ unit compiles with `-fno-exceptions`, other than a unit that includes the headers of PyTorch (§V). No code of the tree throws through `__cxa_throw`: error paths are a `fixy::Result` (`std::expected` in code that does not use the base yet) or a cold `[[noreturn]]` helper that calls `std::abort()` (§XII). The guard reads each static library of the tree, and it refuses a reference to `__cxa_throw` or `__cxa_rethrow`, also one that a library header makes. It admits a throw of `std::bad_alloc` or `std::bad_array_new_length`, and a row `throw` of `utils/ledgers/artifact-symbols.txt` admits the function of each other such throw, with its reason. Each throw helper of libstdc++, such as `std::__throw_length_error`, is a finding too. The base admits one only with a row `throw`, and each other library holds its helpers on a count that only falls (§XII) |
| RTTI | `-fno-rtti`, and the rule `artifact-symbols` | Each C++ unit compiles with `-fno-rtti`, other than a unit that includes the headers of PyTorch (§V). The tree holds zero `dynamic_cast`, zero `typeid`, zero `std::type_info`, and every `virtual` lives in a planning document. Dispatch is a `kind` enum plus `static_cast`. The guard checks that the artifact references no `__dynamic_cast` and defines no typeinfo or vtable, other than those of a class that a row `vtable` of `utils/ledgers/artifact-symbols.txt` admits: the `std::thread::_State_impl` classes that `std::jthread` uses |
| Coroutines on hot path | discipline | Heap allocation, unpredictable latency |
| `volatile` for concurrency | P1152R4 deprecated | `volatile` does not order; use `std::atomic` |
| `[=]` capturing `this` | P0806R2 deprecated; `-Werror=deprecated-this-capture` | Lifetime footgun |
| `memory_order::consume` | P3475R2 deprecated; `-Werror=deprecated-declarations` | Compilers promote to acquire anyway |
| VLAs (`int arr[n]`) | `-Werror=vla` | Stack UB |
| C-style casts | `-Werror=old-style-cast` | Silent UB conversions |
| `reinterpret_cast` | The kind `reinterpret-cast` of the rule `banned` (`utils/assay/guard/engines/tsast/banned.py`) reads the parse tree of `include/`, `src/` and `vessel/`. No row of the ledger of the rule admits a cast | Use `std::bit_cast<T>` for value reinterpretation, with the limits of §IV. Use `foundation::lifetime::start_as_array` (`include/foundation/core/Array.h`) for a lifetime start over bytes, and `<simd>` first-class intrinsic interop for SIMD |
| `const_cast` | `-Werror=cast-qual` | Casting away const is almost always wrong |
| `[[gnu::const]]` | The kind `const-attribute` of the rule `banned` reads each C++ file of the tree. No row of the ledger of the rule admits the attribute | The attribute states that the function reads no memory, and GCC does not test it. When the function reads memory, GCC can drop a store before the call. Use `[[gnu::pure]]` |
| Static downcast (`static_cast<Derived*>`) | N/A — no inheritance in data types | We have no `virtual` |
| Implicit narrowing | `-Werror=conversion -Werror=sign-conversion` | Silent truncation |
| Float `==` | `-Werror=float-equal` | Use `std::abs(a-b) < eps` or exact bit compare |
| Uniform init with `initializer_list` surprises | discipline | `std::vector<int>{10,20}` is 2 elements, not 30; we ban vector anyway |
| Most vexing parse (`Widget w();`) | discipline | Always `Widget w{};` |
| Trigraphs, `register`, `auto_ptr` | already removed from standard | — |

---

## IV. Library Types — Opt Matrix

At the end of the migration, the families of §XXII replace these tables. The opt-in rows apply to the base only, because a quarantined file uses only the std names of the admitted list (§XXII).

### Opt IN

| Type | Purpose |
|---|---|
| `std::inplace_vector` (C++26) | Bounded fixed-capacity container, no heap |
| `std::function_ref` (C++26) | Non-owning callable for Mimic callbacks |
| `std::mdspan` (C++23) | Multi-dim span for tensor metadata views |
| `std::expected<T,E>` (C++23) | Error paths without exceptions |
| `std::flat_map` / `std::flat_set` (C++23) | Sorted vector container, cache-friendly |
| `std::move_only_function` (C++23) | Move-only callable |
| `std::start_lifetime_as` (C++23) | Only `include/foundation/Lifetime.h` can name it, and the rule `owners` refuses each other use. A lifetime start over bytes uses `foundation::lifetime::start_as_array` of `include/foundation/core/Array.h` |
| `std::bit_cast` (C++20) | A copy of the bits of a value into a different type. The result is undefined behavior when the bit pattern is no value of the destination type. For a `bool` from the byte 2, a constant evaluation gives `false`. At run time, `-O0` gives a value that is true in a condition and not equal to `true`, and `-O3` gives `true`. New code does not use `std::bit_cast` to make a `bool` or a value of an enumeration. In a quarantined file, the restriction `plain-result` of its admit row refuses a destination type that holds one (§XXII). A value from outside the program, such as the bytes of a file or of the wire, becomes a value of an enumeration only after a comparison with its enumerators. The Scalar family replaces `std::bit_cast` (§XXII). The admitted list keeps it until that change is on main |
| `std::saturating_add` / `saturating_sub` / `saturating_mul` (C++26) | Saturation arithmetic at size-math sites. libstdc++ 16 declares these names in `<numeric>` and has no `std::add_sat`. Call sites use `saturating_add` / `saturating_sub` / `saturating_mul` of the Scalar family (`include/foundation/core/Arithmetic.h`), which use the overflow builtins and no `<numeric>` |
| `std::breakpoint()` (C++26) | Hardware breakpoint for debug asserts. **libstdc++ 16 status:** the `<debugging>` header declares the symbol, and the library ships no definition — use the `foundation::detail::breakpoint*` stand-ins in `include/foundation/Platform.h` |
| `std::unreachable()` (C++23) | Do not use it in new code. `-D_GLIBCXX_ASSERTIONS` (Debug, TSan and UBSan-strict) makes it a trap. Release, verify and PGO keep `__builtin_unreachable()`, and a call of it is undefined behavior. A switch that misses a case then traps in Debug and is undefined in Release. When a value outside the enumerators is possible, the `default` arm calls `fixy::unreachable()` (`foundation::core::unreachable()` in the base, `include/foundation/core/Report.h`). That call ends the process in each build. Only three test files name `std::unreachable()`. `test/shape/core_shapes.cpp` calls it in an `ORACLE` opt-out region, as the raw form that the rule `codegen-shapes` compares with `fixy::unreachable()`. The plant `utils/plants/quarantine/plant-pending/` of the plugin calls it, and the witness of the plugin shows that the call is a finding. The flag matrix names it only in unevaluated operands. The Report family replaces it, and the admitted list does not admit it (§XXII) |
| `std::countr_zero` / `popcount` (C++20) | Bit manipulation primitives |
| `std::span` (C++20) | Pointer+count replacement |
| `std::jthread` (C++20) | Auto-joining thread, no destructor-terminate |
| `<simd>` (C++26 P1928R15) | The library reference. Project code does not include `<simd>`: the `foundation::simd` facade (§VIII) builds on the GCC vector extensions, which compile the same way on x86 and ARM. The library does per-ISA dispatch internally. **CRITICAL spelling note:** libstdc++ 16 ships under `namespace std::simd` (NOT `std::datapar` from ISO; no bridging aliases). **Vec is `std::simd::vec<T,N>`** (alias for `basic_vec<T,Abi>`); ISO `basic_simd`/`simd` names DO NOT exist. **Mask is `std::simd::mask<T,N>`** (alias for `basic_mask<Bytes,Abi>` — first param is byte size, NOT element type); ISO `basic_simd_mask`/`simd_mask` DO NOT exist. **Vec subscript is value-returning const** — use the generator constructor `V([](auto lane){ return ...; })` for per-lane construction, NOT `result[i] = x`. **Compare returns mask, NOT bool:** `v == w` yields `mask_type`; `if (v == w)` fails. Wrap with `all_of(v == w)`, `none_of(v != w)`, etc. Mask also has NO `operator bool` — `if (mask)` fails; use `if (any_of(mask))`. **`select` is NOT re-exported into plain `std::`** (only `min`, `max`, `minmax`, `clamp` are). **x86-only gate:** `bits/version.h` requires `__SSE2__` — on AArch64/Graviton, `<simd>` is empty. Use `<experimental/simd>` (`std::experimental::parallelism_v2`) for ARM + math; see separate row. **FTM:** `__cpp_lib_simd` is never defined; internal gate is `__glibcxx_simd 202506L` requiring `__SSE2__` + structured bindings ≥202411 + expansion statements ≥202411. We don't gate per the no-feature-guards rule. **Shipped:** all loads/stores (6 overloads each: range / iter+n / iter+sentinel × masked/unmasked), all reductions (`reduce(v[, mask][, op[, identity]])`, `reduce_min/max(v[, mask])` — noexcept; `reduce(v, op)`/`reduce_{min,max}_index` NOT noexcept), all mask reductions (`all_of`, `any_of`, `none_of`, `reduce_count`, `reduce_min_index`, `reduce_max_index`), all element-wise algorithms (`min`, `max`, `minmax`, `clamp`, `select`), `chunk`, `cat` (signature under open LWG review), `permute`, public struct templates `rebind<T,V>` / `resize<N,V>` / `alignment<V,T>` plus `_t`/`_v` aliases, `zero_element`, `uninit_element`, all flag constants (`flag_default`, `flag_aligned`, `flag_overaligned<N>`, `flag_convert`). **First-class intrinsic interop:** `basic_vec` has ctors AND `operator _NativeVecType()` conversions for raw `[[gnu::vector_size]]` builtins AND x86 `__m128`/`__m256`/`__m512` — drop in/out of `<immintrin.h>` at zero cost without `bit_cast`. **Missing entirely:** all math (`sin`/`cos`/`sqrt`/`fma`/`abs`(fp)/...), all bit-manipulation (`popcount`/`rotl`/`byteswap`/`bit_ceil`/...), all complex math (`real`/`conj`/`polar`/...), all Bessel/special functions, public `iota` (libstdc++ has `__iota` as private); `foundation::simd::iota_v<V>()` gives it for the facade. **DetSafe rule:** integer reductions only — FP reductions are forbidden because a chunked fold reorders operations and IEEE rounding diverges across AVX-512 / AVX2 / NEON. The `foundation::simd::DetSafeSimd<V>` concept keeps FP types out of every facade reduction |
| `<experimental/simd>` (parallelism v2, TS) | Fallback for (a) ARM/Power/SVE targets where `<simd>` is gated out by `__SSE2__` and (b) math functions (`sin`/`cos`/`sqrt`/`exp`/`log` on vec) that `<simd>` does not provide. Namespace `std::experimental::parallelism_v2` (inline under `std::experimental`). FTM `__cpp_lib_experimental_parallel_simd = 201803`. Not deprecated — still maintained, has dedicated `simd_neon.h`, `simd_sve.h`, `simd_ppc.h`, `simd_math.h` (1501 lines). Use only where `<simd>` is unavailable; DetSafe rule still applies (no FP reductions) |
| `std::atomic<T>::fetch_max` / `fetch_min` (C++26 P0493R5) | Monotonic update without CAS retry loop; replaces the `Monotonic<T>::bump` CAS pattern. **libstdc++ 16.0.1 status:** shipped (`__cpp_lib_atomic_min_max = 202403L`) — for `atomic<integral>`, `atomic<T*>`, `atomic<floating>` (including `_Float16/32/64/128`, `__bf16`), AND all three `atomic_ref` specializations. Uses `__atomic_fetch_min/max` builtins when available; else CAS-loop fallback. Free-fn `atomic_fetch_{min,max}[_explicit]` exists for `atomic<T>*` (NOT for `atomic_ref`, per spec) |
| `std::atomic_ref<T>` (C++20 P0019R8, C++26 bump) | Atomic operations on externally-owned storage. **libstdc++ 16.0.1 status:** shipped. FTM `__cpp_lib_atomic_ref = 201806L` in C++20 mode, bumps to `202603L` in C++26 mode. Full API: `load`/`store`/`exchange`/`compare_exchange_*`/`fetch_*`/`wait`/`notify_one`/`notify_all`. `atomic_ref<const T>` exposes read-only subset. Padding-bits handling (P3475R2) is behaviorally present via `__compare_exchange<_AtomicRef=true>` CAS-retry using `__builtin_clear_padding`, though `__cpp_lib_atomic_ref_padding_bits` FTM is NOT advertised |
| `std::atomic_ref<T>::address()` (C++26 P2929R1) | Bench/diagnostic — verify the atomic points where the planner said it does. **libstdc++ 16.0.1 status:** shipped in C++26 mode. Rides on `__cpp_lib_atomic_ref >= 202603L` bump; no dedicated FTM. `constexpr noexcept`; returns `const void*`/`void*` (volatile-qualified as applicable) |
| `std::atomic<T>::wait` / `notify_one` / `notify_all` (C++20 P1135R6) | Efficient wait-for-change on atomic. **libstdc++ 16.0.1 status:** shipped. FTM `__cpp_lib_atomic_wait = 201907L`. On Linux uses raw `futex` syscall (4-byte aligned `__platform_wait_t`); on FreeBSD 64-bit uses its native 64-bit futex; elsewhere falls back to mutex+condvar proxy wait (so latency is higher on non-Linux). `atomic_flag` + free-fn `atomic_wait[_explicit]`/`atomic_notify_*` also shipped. **Hot-path rule still stands:** this is futex-backed, latency is 1-5 µs — keep spinning with `_mm_pause` for intra-core waits ≤40 ns |
| `std::atomic<shared_ptr<T>>` / `std::atomic<weak_ptr<T>>` (C++20 P0718R2) | Atomic reference-counted pointer — one-stop publication when a DAG branch replaces a shared object. **libstdc++ 16.0.1 status:** shipped. FTM `__cpp_lib_atomic_shared_ptr = 201711L`. `is_always_lock_free = false` — uses internal `_Sp_atomic` with packed refcount+pointer. Full API incl. `wait`/`notify_*`. Not appropriate for hot-path atomic — the refcount CAS serializes readers. Use for Keeper/Cipher warm-tier shared state updates |
| `std::atomic_signed_lock_free` / `std::atomic_unsigned_lock_free` (C++20 P1135R6) | Type aliases to the widest integer atomic that is always-lock-free on the target. **libstdc++ 16.0.1 status:** shipped. FTM `__cpp_lib_atomic_lock_free_type_aliases = 201907L`. Use for counters where portability of the lock-free guarantee matters more than exact width |
| `<debugging>` — `breakpoint_if_debugging`, `is_debugger_present` (C++26) | Pause when debugger attached, continue otherwise.  No failure arm uses it: each failure arm ends by SIGABRT, also under a tracer. **libstdc++ 16 status:** header declares but symbols absent from libstdc++.so — use the `foundation::detail::*` stand-ins in `include/foundation/Platform.h` |
| `std::latch` / `std::barrier` / `std::counting_semaphore` (C++20) | Pool throttling, one-shot init, fan-in waits — replace bespoke atomic+spin where ≥100 ns latency is acceptable |
| `std::source_location` (C++20) | Call-site capture. The macro prefix maps of the build make `file_name()` a path from the source root (§XXII "The families on main"). The Report family replaces it with `Site`, which `__builtin_FILE`, `__builtin_LINE` and `__builtin_FUNCTION` give with the same path (§XXII) |
| `std::is_sufficiently_aligned`, `std::aligned_accessor` (C++26) | Typed alternatives to `__builtin_assume_aligned`. **libstdc++ 16.0.1 status:** shipped (`__cpp_lib_is_sufficiently_aligned`/`aligned_accessor = 202411`) |
| `std::philox_engine` (C++26) | Standard counter-based RNG; cross-reference Crucible's `Philox.h` for bit-equivalence. **libstdc++ 16.0.1 status:** shipped (`__cpp_lib_philox_engine = 202406`) |
| `std::is_layout_compatible_with`, `std::is_pointer_interconvertible_with_class` (C++20) | Semantic companion to `static_assert(sizeof(T) == N)` for layout-strict structs |

#### Blocked on libstdc++ 16.0.1 (revisit when shipped)

These C++26 library features are spec'd and the project will adopt them, but libstdc++ 16.0.1 rawhide does not ship the implementation yet. Do not write code that depends on them today.

| Type | Intended use | Blocking FTM |
|---|---|---|
| `std::is_within_lifetime` (P2641R4, C++26) | Debug-time UAF detection in `Linear<T>` / `ScopedView<>` (consteval-only — needs compiler lifetime tracking, not shimmable) | `__cpp_lib_is_within_lifetime` undefined |
| `std::atomic<T>::wait_for` / `wait_until` (P2643R2, C++26) | Timed atomic wait — bounded fallback for cross-thread wait on a counter with timeout. The backing machinery (`__atomic_wait_address_until[_v]`, `__atomic_wait_address_for[_v]`) already exists in `bits/atomic_timed_wait.h` (used by `<semaphore>::try_acquire_for/until`) but public `atomic::wait_for`/`wait_until` member functions are NOT wired | `__cpp_lib_atomic_timed_wait` undefined |
| `__cpp_lib_atomic_ref_padding_bits` FTM (P3475R2, C++26) | Feature-detection for padding-bit-aware `compare_exchange` on `atomic_ref`. **Behavior already present** — `__compare_exchange<_AtomicRef=true>` in `bits/atomic_base.h` does up-to-3 CAS-retry with `__builtin_clear_padding` — but the FTM is undefined, so feature detection via the paper-prescribed macro fails. Crucible doesn't depend on this FTM, just flagged for awareness | `__cpp_lib_atomic_ref_padding_bits` undefined |

### Opt OUT

| Type | Why |
|---|---|
| `std::function` | Type-erased, heap-allocated, indirect call; use `fixy::CallRef` or templated `auto&&` |
| `std::any` | Heap + type erasure |
| `std::regex` | 10-100× slower than alternatives, throws, huge code size |
| `std::async` | Launches threads, heap, ambiguous semantics |
| `std::promise`/`std::future` | Heap + mutex; use atomic flags + SPSC signal |
| `std::shared_mutex` | Often slower than plain mutex; we use neither on hot path |
| `std::thread` raw | Start a thread through `mint_permission_fork` or the pipeline mints (CLAUDE.md section 3) |
| `std::endl` | Flushes; use `'\n'` |
| `std::vector<bool>` | Proxy iterators, not really a container; use `fixy::BitSet` or `fixy::HeapBitSet` |
| `std::vector::reserve` (anywhere) | **Banned** (the kind `vector-reserve` of the rule `banned` reads `include/`, `src/` and `bench/`, and a row of `utils/ledgers/banned.txt` admits a call with its reason) — signals wrong container choice. `vector::push_back` past capacity is **O(n)** (copies every existing element to the new buffer); reserve only delays the first O(n) spike, doesn't eliminate it. The "amortized O(1)" story hides three real costs: (1) **tail-latency**: each individual growth event is O(n), fatal for p99 budgets; (2) **silent perf cliff**: move-during-growth requires `noexcept` move ctors or falls back to **copy** without warning; (3) **heap churn**: every growth allocates new + frees old, fragments the allocator. Replacements: known max → `fixy::FixedList<T, N>` (compile-time bound, zero heap, true O(1) append, and an append into a full list gives `Full`); known exact size at construction → a `fixy::HeapArray<T>` of N elements, filled by index (one allocation, no growth); truly unbounded → the `SegmentList<T>` of `include/foundation/core/SegmentList.h`, whose append allocates one segment at most and moves no element (rare in practice; usually means you should have used arena-backed storage). Hot path: arena, never vector at all (HS10 in §XVIII) |
| `std::vector::push_back` on growth-uncertain hot paths | Same root cause as the reserve ban — growth event is O(n) with hidden allocator interaction. Use `fixy::FixedList<T, N>` for type-encoded bounds or arena allocation for unbounded cold growth |
| `std::cout` / `std::cerr` on hot path | Synced with stdio; use `fprintf(stderr, ...)` for debug |
| `std::printf` / `std::format` on hot path | Formatting cost; reserve for debug paths |
| `std::rand()` / `std::srand()` | Global state, poor quality; Philox only |
| `std::this_thread::sleep_for` | Already banned per ThreadSafe |
| `std::string` in hot-path structs | 32 B SSO, breaks memcpy; `fixy::FixedText`, or a `fixy::TextView` with an explicit lifetime |
| `std::unordered_map` | Chained buckets, pointer chasing; Swiss table open-addressing |
| `std::map` | Red-black tree, pointer chasing; a sorted `fixy::HeapArray` with `fixy::find_lower_bound_by_key` |
| `std::shared_ptr` | Atomic refcount, heap; a `Ref` from a `BumpArena`, or one owner in a `fixy::Box<T>` |
| `std::ranges` pipelines | Compile-time bloat, debug-build performance cliff |
| `std::optional` on hot path | +1 B tag + branch; `fixy::Option<T>`, which reads a niche of `T` when `T` has one, or a `kind` enum sentinel |
| `std::variant` on hot path | Visitor dispatch; `kind` enum + `static_cast` |
| Bitfields | Often slower than manual shift+mask; manual bits |
| `std::codecvt` | Deprecated, broken API |
| `std::rcu` / `<hazard_pointer>` (C++26) | We publish via `AtomicSnapshot<T>` + `atomic_ref` — finer control, DetSafe-documented; stdlib variants add overhead we don't need. **libstdc++ 16.0.1 status:** not shipped (`__cpp_lib_rcu` / `__cpp_lib_hazard_pointer` undefined) — banning the policy now ensures no one reaches for them later when they do land |
| `std::simd` FP reductions (`reduce_*` on float/double) | ISA-dependent rounding; breaks DetSafe bit-equality across platforms. Integer reductions are safe |
| `std::linalg` (C++26) | HS9 bans vendor BLAS; `<linalg>` dispatches through one anyway. **libstdc++ 16.0.1 status:** not shipped (`__cpp_lib_linalg` undefined) — policy ban applies once it lands |
| `std::copyable_function` (C++26) | Heap allocation risk on capture-heavy lambdas; prefer `fixy::CallRef` (borrow), and a `fixy::Box<T>` when ownership is needed |

---

## V. Compiler Flags

### Common (every build)

**Each C++ unit compiles with `-fno-exceptions` and `-fno-rtti`, other than a
unit that includes the headers of PyTorch.** The root `CMakeLists.txt` gives
the two flags. PyTorch raises `c10::Error` through its API, so the target
`crucible_torch_headers` of `vessel/torch/CMakeLists.txt` gives `-fexceptions`
and `-frtti` to each unit that includes its headers, and the later flag wins.
A test that stands for such a unit gives the flags itself, and so does a bench
whose pinned reference raises (`RAISES` of `crucible_bench_reference`).
A raise that passes a frame with no exceptions runs no cleanup of that frame.
So `libcrucible_vessel.so` and `libcrucible_level.so`, which include no header
of PyTorch, call no code that can raise. The test `vessel_inline_copies`
refuses an inline copy at the boundary that can unwind in two ways. A
container or a view of the standard library still raises inside libstdc++,
through a throw helper such as `std::__throw_length_error`. The rule
`artifact-symbols` holds each such reference on the artifact, where a throw of
an instantiated library header is also visible (§XII).

```
-std=c++26                           C++26, with no GNU dialect
-fcontracts                          P2900 contracts
-freflection                         P2996 reflection
-fno-exceptions                      no landing pad, no unwind call (not in a unit with PyTorch)
-fno-rtti                            no typeinfo (not in a unit with PyTorch)
-fno-strict-overflow                 signed overflow wraps (not in the ubsan-strict preset)
-fno-delete-null-pointer-checks      the optimizer keeps each null check
-ftrivial-auto-var-init=zero         P2795R5: zero fill of each uninitialized stack variable
-fstack-protector-strong             stack canaries
-fstack-clash-protection             stack clash guard pages
-fcf-protection=full                 Intel CET (aarch64: -mbranch-protection=standard)
-mno-outline-atomics                 aarch64 only: each atomic in line, no outline atomic of libgcc
-fno-omit-frame-pointer              readable traces
-fno-plt                             direct calls
-fno-semantic-interposition          inlining across translation units
-fvisibility=hidden                  hidden symbols
-fvisibility-inlines-hidden          hidden inline functions
-ffunction-sections                  one function in each section
-fdata-sections                      one variable in each section
-fno-common                          no tentative definitions
-fstrict-flex-arrays=3               strict rules for flexible arrays
-fsized-deallocation                 sized `delete`
-fstrict-enums                       the optimizer uses the range of each enum
-fconstexpr-ops-limit=33554432       CRUCIBLE_CONSTEXPR_OPS_LIMIT of the root CMakeLists.txt (§XV)
-D_FORTIFY_SOURCE=3                  glibc bounds checks
```

`cmake/FpStrict.cmake` gives each target the FP floor: `-fno-fast-math`,
`-ffp-contract=off`, `-fno-associative-math`, `-fno-reciprocal-math`,
`-fno-finite-math-only`, `-fsignaling-nans`, `-frounding-math` and
`-ftrapping-math`. With `-ffp-contract=off`, GCC contracts no multiply and add
into an FMA, also in one statement. No build takes `-fno-math-errno`.

Each build type other than Debug also takes `-fharden-compares`
(`CRUCIBLE_RELEASE_CODE_FLAGS`). No build takes `-fharden-conditional-branches`
or `-fharden-control-flow-redundancy`. These flags defend a binary against
fault injection, and they find no defect in a test. Fault injection is not a
threat to this runtime. `-fharden-conditional-branches` doubles the compares
and the jumps of each hot branch.

Each link of the tree runs the linker mold 3.0.0, which the rows `mold` of the
pin table pin (§I). `cmake/Linker.cmake` gives each executable, shared library
and module `-fuse-ld=mold`, `-B` with the bin directory of the pinned mold,
`-Wl,--threads=N` and `-Wl,--no-fork`. N is the limit of the rule
`build-graph`. Without `-B`, GCC runs an `ld.mold` of `PATH`, such as the mold
of Fedora 44, which cannot read the linker script `libatomic_asneeded.so` of
GCC 16. With its fork, mold links in a child process, and wait4 of the build
launcher then measures only the compiler driver. The file puts the words into
`CMAKE_EXE_LINKER_FLAGS`, `CMAKE_SHARED_LINKER_FLAGS` and
`CMAKE_MODULE_LINKER_FLAGS`. Each `try_compile` of a check then links with mold too.

The rule `build-graph` (`utils/assay/guard/engines/buildsys/build_graph.py`, the
test `guard_build_graph`) refuses a link edge of `build.ninja` with no such
words. On 2026-10-17, a relink of the 364 artifacts of the Debug build took
0.298 s with mold at 4 threads and 1.534 s with GNU ld 2.46.1, less the 0.18 s
of a build with no edge. The largest link took 0.160 s with `--no-fork` and
0.158 s with the fork. The quarantine plugin is a host tool, and
`execute_process` links it at configure time with the default linker of the
compiler.

Each executable of the tree is a position-independent executable (PIE). The
root `CMakeLists.txt` sets `CMAKE_POSITION_INDEPENDENT_CODE`, so each
executable compiles with `-fPIE` and links with `-pie`, and each library
compiles with `-fPIC`. The patched GCC has no `--enable-default-pie`, so the
configure stops when `check_pie_supported()` cannot link a PIE. Each link takes
`-z relro`, `-z now` and `-z noexecstack` from `add_link_options()`, also the
link of a target that does not link `crucible_dialect`. libstdc++ stays a
shared library with the run path of the toolchain (§XVI).

The rule `artifacts` (`utils/assay/guard/engines/elf/artifacts.py`, the test
`guard_artifacts`) reads each executable, shared library and module of `all`.
An executable must be a PIE: the type `ET_DYN` with the bit `DF_1_PIE`. Each
artifact must have a segment `PT_GNU_RELRO`, immediate binding and a segment
`PT_GNU_STACK` with no execute bit. On x86_64, it must have the bits IBT and
SHSTK of the x86 feature property, and on aarch64 the bits BTI and PAC. The
link removes such a bit when one input object does not have it. The error
names each input file of the map of the link with no such bit in its section
`.note.gnu.property`. No ledger row admits a missing property. The same rule
holds the link facts of each artifact (§XXII "The doors (R4, R5)").

`cmake/CodeFlags.cmake` holds the one definition of each flag of the dialect
that changes the machine code, and `crucible_dialect` applies its lists. The
constant-time taint tests and the timing harness of `test/ct` take the same
lists through `crucible_release_code_target()`, so they compile the code of a
Release build in each build type. The test `ct_taint_flags`
(`cmake/CodeFlagsCheck.cmake`) reads the flags of each compile from the CMake
file API. It fails when a target of `test/ct` and the foundation library do not
have the same code flags, apart from the flags that change with the kind of
build. The probe unit of `test/shape` links `crucible_dialect` and is
position-independent, as the foundation library is. It then compiles with the
flags of the foundation library in each build type. The rule `codegen-shapes`
refuses a probe unit with code flags that are not those of the foundation
library, other than the target words such as `-march=native`. The rule compiles
each unit for the fixed targets `x86-64`, `x86-64-v3` and `x86-64-v4` in place
of those words. It reads the flags of `test/ct/dudect.cpp` from the compile
database (§XXII R12).

In each preset, `cmake/BuildLauncher.cmake` puts `loop step` (`utils/assay/loop/step.py`)
in front of each compile command and in front of ccache. It also puts the
launcher in front of each link of an executable or a shared library. The
launcher gives the command to the compiler or the linker unchanged. It writes
the CPU time, the wall time and the peak memory of the step to `<output>.cost`,
and a record of a ccache hit holds no time. The record of a compile also holds
the user instructions of its compiler run, from a hardware counter, when the
host gives an exact count. On a ccache miss, `loop meter-compiler`
counts the compiler run alone, so a direct compile and a miss give the same
count. After a miss, the launcher writes the cost of the step into the cost
store of `utils/assay/core/cost_store.py`, with a key of the bytes of the
object and the command. The record of a hit of the same object keeps that
cost as its last cost, also in a different build directory or work tree.
A step over the limit of its kind, `compile` or `link`, of the measured
rule `step-memory` in `utils/registry.txt` fails, unless a row of that kind
of the ledger of the rule keeps its output with a reason, up to its kept
value (§XV "The budgets of the tree"). A ccache hit gets the same judge, with
the peak memory of the compile that made its object, from the cost store. A step of an output of the directory `bench` of the build has no
judge of its memory. `RLIMIT_CPU` stops a compile at 600 s and a link at 150 s,
except on a GitHub runner (§XV "Compile time", rule 13). Each limit is a hard
stop and not a budget, because no rule judges the CPU time of a step. The limit counts
the user time and the system time. When the host is short of memory, a
process can stay in the kernel for a long time. On 2026-10-12, a compile of 6.6 s of CPU time used
69.2 s of system time and no user time. Then a limit of 60 s stopped it. The
limit is only for a step that does not end. Its soft limit and its
hard limit are equal, so the kernel sends SIGKILL and not SIGXCPU. The GCC 16
driver crashes when SIGXCPU stops the compiler. The launcher adds
approximately 10 ms to each step, and the compile database does not show it.
`utils/assay/core/meter.py` holds the measurement and the record format, and
each launcher imports it. The three commands `utils/bin/guard`, `utils/bin/loop`
and `utils/bin/setup` start each Python module of the package `utils/assay`, and
they refuse a Python older than 3.14.

In each preset, `cmake/LinkMap.cmake` adds `-Wl,-Map=<TARGET>.map` to each link
of an executable, a shared library and a module. mold then writes the map of
the link beside the artifact. The map names each input section that the output
keeps, with its file. It then names each archive member that keeps a section
(`utils/assay/readers/linkmap.py`). It names no cause of a member. The rule
`artifacts` (§XXII "The doors (R4, R5)") reads these maps. On 2026-10-17, the
364 maps of the Debug build held 66 MB. The row
of the rule `build-graph` in `utils/registry.txt` gives the time of a relink
of each artifact.

In each preset, `utils/tools/quarantine/Quarantine.cmake` builds the quarantine
plugin of `utils/tools/quarantine/` at configure time, and puts `-fplugin=` and
the plugin arguments on each C++ compile. A configure that builds the plugin
writes the start and the end of that build to `quarantine/plugin-build-time.txt`
of the build directory. `guard warnings`, the loop history and `loop gauge` print
that wall time, and the wall time of the configure less it, as plain numbers
(§XV "Compile time"). On 2026-10-11, five builds of the plugin took 6.51 s to 7.01 s. The
plugin applies the quarantine rule of §XXII and the contract rule of §XII. `CRUCIBLE_QUARANTINE_MODE` is
`REPORT`, the default, or `ERROR` (§XXII). On 2026-10-09, the plugin added 38 to
236 million user instructions to a compile: 0.44% to 1.64% of six units of 2.3
to 46 billion instructions, and 0.66% of their sum. The argument
`library-records=on` of each compile adds the RTL pass of the records of the
library code (§XXII "The doors (R4, R5)"). On 2026-10-09, that pass added 0.1
to 20 million user instructions to a compile of six units of 0.7 to 35 billion
instructions, and 0.057% of their sum. The argument `must-consume=on` of each
compile adds the rule `must-consume` (§L0). On 2026-11-12, that rule added 6 to
50 million user instructions to a compile of six units of 5.0 to 45.3 billion
instructions: 0.11% to 0.28% of the compile with the plugin, and 0.15% of their
sum. The argument `linear-shapes=on` of each compile adds the six rules of the
shapes of the family linear (§L0). On 2026-11-12, those rules added 5 to 42
million user instructions to a compile of the same six units: 0.06% to 0.26% of
the compile with the plugin, and 0.10% of their sum. The rule `binding-hook` of
`utils/tools/quarantine/binding.cpp` reads each body of each compile, with no
argument. On 2026-11-12, that rule added 4 to 41 million user instructions to a
compile of six units of 3.2 to 38.9 billion instructions: 0.03% to 0.15% of the
compile with the plugin, and 0.08% of their sum. The rule `borrow-match` of
`utils/tools/quarantine/borrow.cpp` reads each body of each compile too. On
2026-11-12, that rule added 3 to 34 million user instructions to a compile of
six units of 4.3 to 45.9 billion instructions: 0.06% to 0.09% of the compile
with the plugin, and 0.07% of their sum. The argument `base-namespace=on` of
each compile adds the rule `base-namespace` (§XXII "The base and the quarantined
tree (R1)"). On 2026-11-13, that rule added 1.3 to 6.6 million user
instructions to a compile of six units of 2.8 to 39.2 billion instructions:
0.01% to 0.09% of the compile with the plugin, and 0.03% of their sum. The argument
`fresh-brand=on` of each compile adds the rule `fresh-brand` (§XXI "Fresh
brands"). On 2026-11-13, that rule added 2.7 to 20.5 million user instructions
to a compile of six units of 3.7 to 39.2 billion instructions: 0.05% to 0.09%
of the compile with the plugin, and 0.06% of their sum. The
argument `definition-home=on` of each compile adds the rule `definition-home`
(§XXII "The base and the quarantined tree (R1)"). On 2026-11-13, that rule
added 0.4 to 13.9 million user instructions to a compile of six units of 3.9
to 39.2 billion instructions: 0.003% to 0.22% of the compile with the plugin,
and 0.04% of their sum. The sentinel unit of a base header pays the most. ccache ignores the paths in the plugin arguments, so
the build directories of two work trees share the cache. ccache also hashes
the enforce rows of the rule table.

### Debug preset

```
Common flags +
-O1 -g                                section 0 of CMakeLists.txt. The wrappers inline at -O1, not at -Og
-D_GLIBCXX_ASSERTIONS=1               libstdc++ bounds checks (section 3.15)
-D_GLIBCXX_SANITIZE_VECTOR=1          ASan annotations of the vector capacity (section 3.15)
```

A Debug build gives no contract semantic flag, so the GCC default `enforce`
applies. The `default` preset puts `-fsanitize=address` and
`-fno-sanitize-recover=all` on each target, and
`-fsanitize=undefined,bounds-strict` on each test executable. The `tsan` preset
puts `-fsanitize=thread` and `-Wno-tsan` on each target. The `ubsan-strict`
preset puts `-fsanitize=undefined,float-cast-overflow,float-divide-by-zero,bounds-strict`
on each target, and it removes `-fno-strict-overflow`. No build sets
`-D_GLIBCXX_DEBUG`, because that macro changes the layout of each container.

### Release preset

The `release` preset sets `CMAKE_CXX_FLAGS` to `-O1 -march=native -DNDEBUG -g`.
CMake appends `CMAKE_CXX_FLAGS_RELEASE` (`-O3 -DNDEBUG`) after it, and GCC uses
the last `-O`, so each Release TU compiles at `-O3`. The `pgo` and `pgo-release`
presets add the profile flags of `CRUCIBLE_PGO` (§VIII).

```
Common flags +
-O1 ... -O3                           GCC uses the last level, -O3
-march=native
-DNDEBUG
-g                                    frame information for profiling
-fharden-compares                     CRUCIBLE_RELEASE_CODE_FLAGS, cmake/CodeFlags.cmake
-fcontract-evaluation-semantic=observe  the Release default. It does the check
                                      and reports a violation. The handler
                                      aborts, so a violation ends the process.
                                      §XII names the TUs outside this policy.
```

No build sets `-mtune=native`, `-flto=auto`, `-fvect-cost-model=unlimited`,
`-mprefer-vector-width=512`, `-fipa-pta`, `-fgraphite-identity` or
`-floop-nest-optimize`. No build sets `-fno-trapping-math`, because the FP
floor sets `-ftrapping-math`. A Release build has no `-D_GLIBCXX_ASSERTIONS`.
That macro adds a bounds check to each `operator[]` of `std::array`,
`std::span` and `std::vector`, also on the hot path.

### Verify preset

The `verify` preset inherits `release` and makes two changes. It removes `-DNDEBUG` from `CMAKE_CXX_FLAGS` and `CMAKE_CXX_FLAGS_RELEASE`. It sets `CRUCIBLE_VERIFY=ON`, which changes the Release contract semantic from `observe` to `enforce` (§XII). The preset does not add `-fanalyzer`. The separate `analyzer` preset sets `CRUCIBLE_ANALYZER=ON`, which adds `-fanalyzer` to a Debug build. The internal small-SMT verification tier is reserved for residual integer-arithmetic obligations (deferred — interim: contracts-only). No external solver dependency: Crucible ships no Z3, no CVC, no proprietary SMT engine, period.

### Never (kills determinism or wastes perf)

```
-ffast-math                       breaks IEEE 754 — kills BITEXACT
-funsafe-math-optimizations       same
-fassociative-math                reorders FP
-fno-signed-zeros                 breaks IEEE
-ffinite-math-only                assumes no NaN/Inf
-ffp-contract=fast                cross-statement FMA (bits can differ)
-fno-strict-aliasing              disables TBAA, big perf loss
-fshort-enums                     non-portable ABI
-fpermissive                      accepts non-conforming code
-ftrapv                           traps on signed overflow — expensive
-fwrapv                           ~1% global perf cost; use `foundation::sat::*_sat` at sites
-funroll-all-loops                bloats icache; per-loop pragma instead
```

---

## VI. Warnings Promoted to Errors

All UB-adjacent and lifetime-adjacent warnings are hard errors.

```
-Werror=return-type
-Werror=uninitialized
-Werror=maybe-uninitialized
-Werror=null-dereference
-Werror=nonnull
-Werror=nonnull-compare
-Werror=shift-count-overflow
-Werror=shift-count-negative
-Werror=shift-negative-value
-Werror=stringop-overflow
-Werror=stringop-truncation
-Werror=array-bounds
-Werror=restrict
-Werror=dangling-pointer=2
-Werror=use-after-free=3
-Werror=free-nonheap-object
-Werror=alloc-size-larger-than
-Werror=mismatched-new-delete
-Werror=mismatched-dealloc
-Werror=implicit-fallthrough
-Werror=format-security
-Werror=format-nonliteral
-Werror=aggressive-loop-optimizations
-Werror=aliasing
-Werror=cast-qual
-Werror=conversion
-Werror=sign-conversion
-Werror=arith-conversion
-Werror=enum-conversion
-Werror=old-style-cast
-Werror=float-equal
-Werror=vla
-Werror=type-limits
-Werror=switch
-Werror=switch-default
-Werror=pessimizing-move
-Werror=redundant-move
-Werror=self-move
-Werror=deprecated-copy
-Werror=deprecated-copy-dtor
-Werror=return-local-addr
```

Non-error warnings (informational, not yet hard):
- `-Wpadded` (off). A class can have a padding byte, except the element type of a large fixed list, which the rule `padded-list` of the quarantine plugin rejects (§XV "Compile time")

Sections 1.8 and 3.10 of `CMakeLists.txt` turn on `-Wsuggest-override`, `-Wsuggest-final-types`, `-Wsuggest-final-methods` and four forms of `-Wsuggest-attribute`: `noreturn`, `format`, `malloc` and `returns_nonnull`. `-Werror` makes each one an error. No build takes `-Wsuggest-attribute=cold`. GCC suggests `cold` for a function when each path of the function reaches a cold call. GCC reads those paths after the inlining of the target. The aarch64 Release build gave that warning on a source that the x86_64 build compiles clean, and no build on the x86_64 host can find it. Review rule: a constructor, a destructor or another function on the normal path of a hot caller has no `cold` attribute. GCC compiles a caller that reaches a cold call on each path as an unlikely function, for size.

---

## VII. Attributes and Macros

`include/foundation/Platform.h` provides these. Use them deliberately.

```cpp
// ── Inlining control ──────────────────────────────
#define CRUCIBLE_INLINE       [[gnu::always_inline]] inline
#define CRUCIBLE_HOT          [[gnu::hot, gnu::always_inline]] inline
#define CRUCIBLE_COLD         [[gnu::cold, gnu::noinline]]
#define CRUCIBLE_FLATTEN      [[gnu::flatten]]      // inline all calls inside
#define CRUCIBLE_NOINLINE     [[gnu::noinline]]

// ── Purity (optimizer can CSE / move) ─────────────
#define CRUCIBLE_PURE         [[gnu::pure, nodiscard]]    // depends on args + memory

// ── Pointer contracts ─────────────────────────────
#define CRUCIBLE_NONNULL              [[gnu::nonnull]]
#define CRUCIBLE_RETURNS_NONNULL      [[gnu::returns_nonnull]]
#define CRUCIBLE_MALLOC               [[gnu::malloc]]      // returned ptr doesn't alias
#define CRUCIBLE_ALLOC_SIZE(n)        [[gnu::alloc_size(n)]]
#define CRUCIBLE_ASSUME_ALIGNED(n)    [[gnu::assume_aligned(n)]]

// ── Tail call (state machines) ────────────────────
#define CRUCIBLE_MUSTTAIL     [[gnu::musttail]]

// ── Spin pause (hot wait) ─────────────────────────
// x86: __builtin_ia32_pause(), the PAUSE that _mm_pause() wraps, with no
//      intrinsics header — 10-40ns via MESI invalidation
// ARM: yield instruction
CRUCIBLE_SPIN_PAUSE
```

Use in function bodies:

```cpp
// Runtime alignment hint → optimizer assumes alignment from here on
p = static_cast<decltype(p)>(__builtin_assume_aligned(p, 64));

// Compile-time invariant
[[assume(n > 0 && n % 8 == 0)]];

// Likely/unlikely
if (cache_hit) [[likely]] { ... } else [[unlikely]] { ... }

// A switch that handles each enumerator. -Werror=switch-default makes the
// default arm necessary, and the arm ends the process in each build (§IV).
switch (kind) {
    case Kind::A: ... return x;
    case Kind::B: ... return y;
    case Kind::C: ... return z;
    default: fixy::unreachable();
}
```

Use `__restrict__` on non-aliasing pointer params in inner loops — unlocks auto-vectorization:

```cpp
void scan(const T* __restrict__ in, U* __restrict__ out, size_t n);
```

---

## VIII. Performance Discipline

### Data layout

```
L1d:  48 KB   (~750 × 64B lines)    ~4-5 cycles
L2:   2 MB    (~30K lines)           ~12-20 cycles
L3:   ~30 MB (shared)                ~35-50 cycles
DRAM:                                 ~200-300 cycles
```

Rules:

1. **Hot working set fits in L1.** Budget 48 KB per core. Measure with `perf stat -e L1-dcache-loads,L1-dcache-load-misses`.
2. **SoA over AoS.** Iteration reads one field across N rows → one cache line per field vs N lines per row.
3. **`alignas(64)`** every atomic that crosses threads. False sharing = 40× slowdown.
4. **Pack cold fields into separate structs** or explicit trailing padding.
5. **Struct member ordering**: largest to smallest to minimize implicit padding, OR explicit `uint8_t pad[N]{}` for deterministic layout.
6. **No pointer chasing on hot path.** Contiguous arrays + indices, not linked lists.
7. **`static_assert(sizeof(T) == N)`** on layout-critical structs.

Example — hot ring entry is exactly one cache line:

```cpp
struct alignas(64) TraceRingEntry {
    OpIndex       op_idx;        //  4 B
    SchemaHash    schema_hash;   //  8 B
    ShapeHash     shape_hash;    //  8 B
    MetaIndex     meta_head;     //  4 B
    uint8_t       op_flags;      //  1 B
    uint8_t       pad[39]{};     // 39 B → total 64 B
};
static_assert(sizeof(TraceRingEntry) == 64);
```

### Prefetching

Manual prefetch ahead of loop iterations when stream access pattern is clear:

```cpp
for (size_t i = 0; i < n; ++i) {
    if (i + 16 < n) [[likely]]
        __builtin_prefetch(&data[i + 16], 0, 0);  // read, no temporal locality
    process(data[i]);
}
```

Rule: prefetch 8-16 iterations ahead; `locality = 0` for streaming reads (don't pollute L1 with data you won't revisit).

### Branches

1. `[[likely]]` / `[[unlikely]]` on predictable branches.
2. `__builtin_expect_with_probability(x, v, p)` for explicit probabilities.
3. **Predication**: replace `if (x > limit) x = limit` with `x = fixy::min(x, limit)`. The compiler then gives a `cmov`. `fixy::min` is part of the Scalar family (`include/foundation/core/Compare.h`, §XXII).
4. **Switch on small dense enum** — compiler generates jump table; one indirect branch.
5. A switch that handles each enumerator also has a `default` arm (`-Werror=switch-default`). The arm calls `fixy::unreachable()`, which ends the process in each build, and it does not call `std::unreachable()` (§IV).
6. **Branchless bit tricks** where appropriate: `x & -cond` for conditional zeroing.

### Vectorization

Three tiers:

1. **Auto-vectorization** — clean loops + `__restrict__` + `[[assume]]`. Audit with `-fopt-info-vec -fopt-info-vec-missed`.
2. **The `foundation::simd` facade** (`include/foundation/Simd.h`) — the default for new portable SIMD. It does not include `<simd>`, because the libstdc++ `<simd>` is empty on ARM. It builds its own `vec<T, N>` and `mask` types over the GCC vector extensions. It gives `load` / `store` (and their aligned forms), `iota_v`, `prefix_mask`, the `DetSafeSimd` concept, and AVX-512 detection (`kAvx512Available`, `runtime_supports_avx512`). Its reductions are integer only: `reduce_add` / `reduce_and` / `reduce_or` / `reduce_xor` / `reduce_min` / `reduce_max`. §IV documents the library `<simd>` surface.
3. **GCC builtins** (`__builtin_ia32_*`) — only when the facade cannot express the operation (`vpshufb`, `vpternlog`, `vpcompressd`, `vpgatherdd`, `vpopcntq`) or when math/bit-manip on vec is needed (those C++26 sections aren't shipped in libstdc++ 16). The canonical example is `SwissTable.h`'s `vpcmpeqb + vpmovmskb` probe. A header under `include/` includes no x86 intrinsics header, because the builtin that an intrinsic calls gives the same instruction (§XV "Compile time", rule 4). Compile-time `#ifdef __AVX2__ / __SSE2__` selection — single ISA per build, matches the deployment microarch chosen at `-march=` time.

Crucible's vectorizable hot paths: Philox RNG, hash mixing, TensorMeta extraction, reduction kernels.

### Link-Time Optimization (LTO)

`-flto=auto` — parallel LTO: whole-program inlining, dead code elimination, cross-TU constant propagation. No preset and no CMake file sets it at this time. §V gives what a Release build does: every TU compiles at `-O3`, and the link has no LTO.

### OS / kernel tuning

For production Keeper deployments:

1. **Huge pages**: `madvise(arena_base, size, MADV_HUGEPAGE)` — cut TLB misses.
2. **`mlock()`** hot regions — no page faults on critical path.
3. **CPU affinity**: `pthread_setaffinity_np` — pin fg thread to one core, bg to another.
4. **Kernel CPU isolation**: boot with `isolcpus=4,5,6,7 nohz_full=4,5,6,7 rcu_nocbs=4,5,6,7`.
5. **NUMA-local allocation**: `numa_alloc_onnode()` for arena matching thread's NUMA node.
6. **Avoid SCHED_FIFO unless necessary** — real-time priority can lock the machine.

### Measurement discipline

`cmake --preset bench && ctest --preset stress`

1. Report **p50, p99, p99.9, max** — mean is banned. Tail dominates at distributed scale; a 7 ns mean with 500 ns p99.9 destroys throughput when any worker's worst iteration blocks the rest.
2. Run 10+ iterations. Worst observed is the bound, not the median.
3. `taskset -c <N>` to pin to an isolated core; `std::chrono::steady_clock` or `__rdtsc()` for timing (never `system_clock` — wall-clock jumps break experiments).
4. Variance > 5% = throttling = invalid. Check `dmesg | grep thermal`, re-run on quiet machine.
5. Units: ns per op, μs for setup.

```
✗ "try_push: ~8 ns average over 1M calls"
✓ "try_push: p50=7, p99=10, p99.9=18, max=142 ns (10M calls, max from cold-start cache miss)"
```

### Profiling toolkit — concrete commands

**Aggregate counters** (first look at any hot path):

```bash
perf stat -e cycles,instructions,cache-misses,cache-references, \
             L1-dcache-loads,L1-dcache-load-misses, \
             branch-misses,dTLB-load-misses \
    -- taskset -c 4 ./build/bench/bench_dispatch
```

Healthy fg-dispatch numbers on Tiger Lake / Zen 4 / Sapphire Rapids:
- IPC: 2.5–4.0 (instructions per cycle)
- L1d miss rate: <1%
- Branch miss rate: <0.5%

**Flame graph** (per-function cycle attribution):

```bash
perf record -F 997 -g --call-graph=lbr -- ./build/bench/bench_X
perf script | stackcollapse-perf.pl | flamegraph.pl > flame.svg
```

LBR gives cycle-accurate call stacks with minimal overhead. `-F 997` = ~1 kHz sampling, prime to avoid aliasing with timer tick.

**False-sharing hunt** (cache-line contention):

```bash
perf c2c record -- ./build/bench/bench_X
perf c2c report --stdio
```

Shows per-cache-line HITMs between cores. >1000 HITMs/s on a single line = false sharing. Fix: `alignas(64)` separation.

**Auto-vectorization diagnostics:**

```bash
g++ -O3 -march=native -fopt-info-vec=vec.log \
                      -fopt-info-vec-missed=missed.log \
                      -fopt-info-loop=loop.log ...
```

`missed.log` tells you WHY the vectorizer gave up. Common fixes: `__restrict__`, `[[assume(n%8==0)]]` on trip count, align, remove branch from inner body.

**Inlining diagnostics:**

```bash
g++ -O3 -fopt-info-inline-missed=inline.log ...
```

Catches accidental non-inlining of `CRUCIBLE_INLINE` / `CRUCIBLE_HOT` functions — typically triggered by type-erasure or virtual calls you didn't realize were there.

**Disassembly of a specific function** (audit what the optimizer produced):

```bash
objdump -d --disassembler-options=intel build/bench/bench_X | less
# or
g++ -S -O3 -masm=intel src.cpp -o -
```

Read the hot path's assembly. It's short. If you see a branch you didn't expect, a `lock` prefix you didn't want, or a spill to stack — fix at source.

**Intel PT full trace** (when counters + sampling aren't precise enough):

```bash
perf record -e intel_pt//u -- ./bench_X
perf script -F insn,ip,pid | awk '/hot_function/'
```

Full instruction trace at per-cycle resolution. ~10× overhead but gives exact branch-by-branch history. Reach for when diagnosing rare heisenbugs.

### Operation shape per hot path

Every hot operation has a structural cost shape — what it must do per call. Crucible does not promise specific nanosecond numbers (those vary by workload, system load, cache state, NUMA topology, and contention); the bench suite reports current measurements on the dev hardware.

| Operation | Per-call shape | Notes |
|---|---|---|
| TraceRing push | one acquire/release pair on isolated cache lines | SPSC + `_mm_pause` + `alignas(64)` head/tail |
| Arena bump allocation | bump + mask, no branch, no lock | one cache line touch |
| MetaLog append | one acquire/release pair on isolated cache lines | SPSC, write-combined |
| Cross-core signal wait | bounded by MESI cache-line transfer cost | floor is the interconnect; cross-socket worse than intra-socket |
| Swiss-table lookup (hit) | one open-addressed probe with SIMD compare | Open addressing + SIMD probe |
| Contract check at boundary | one branch under `semantic=observe`; nothing under `ignore` | only four bench TUs and four test targets use `ignore` (§XII) |
| Syscall | kernel-mediated transition | Banned on hot path |
| `malloc` | allocator round-trip | Banned on hot path |

The operations that follow are planned (Phase 4). No shadow handle and no `ExecutionPlan` exist at this time, so the table gives the design shape and not a measured path.

| Planned operation | Per-call shape | Notes |
|---|---|---|
| Shadow handle dispatch | metadata write, no function call | `[[gnu::flatten]]` |
| ExecutionPlan submit (warm) | cache lookup + doorbell write | Cache hit + doorbell |
| ExecutionPlan submit (cold, ≤5 patches) | plan lookup + patch writes + SFENCE + doorbell | one plan creation per fresh shape |

A regression in measured latency on the bench suite is investigated like any other regression — root-cause first, then fix. There is no fixed "budget number" promised in this guide; the bench-suite outputs are the source of truth for the current state of the world on each hardware target.

### Hot functions fit in one cache line

Target: every hot-path function compiles to ≤64 bytes of machine code (one I-cache line fetch). Audit via `objdump -d`. The audit is a review step. No build step or CI guard measures the size of a hot function, and the repository holds no disassembly snapshot. Configure with `-DCRUCIBLE_DUMP_ASM=ON` to write the disassembly of each test and bench binary into the build tree, and read the hot functions there.

If a hot function exceeds 64 bytes of machine code, either (a) the design is wrong (split into hot + cold), (b) a dependency is bloated (eliminate), or (c) the budget was optimistic (document the new budget and notify).

### Cold-path outlining is mandatory

Every `[[unlikely]]` branch body that is more than one return statement or one early-abort is **outlined** to a `[[gnu::cold, gnu::noinline]]` helper function. Rationale: `[[unlikely]]` only steers the branch predictor; it does not prevent the cold body's code from occupying an I-cache line adjacent to the hot path.

Rule: if a `[[unlikely]]` block has more than 8 lines of non-trivial work, outline it. The cold helper sits in `.text.unlikely` (a separate section) and never touches the L1 I-cache during normal execution.

### PGO + AutoFDO for release

Release builds are profile-guided; non-PGO release is a dev build, not production. Typical gain on branchy code: **5-15%**.

```bash
# 1. Collect the profile for this host's tier: configures pgo-generate,
#    builds the benches, runs them, writes pgo/gcc-<version>/<tier>/
python3 utils/bin/loop pgo

# 2. Build with it
cmake --preset pgo && cmake --build --preset pgo
```

The tier is the name the compiler resolves native to (`znver5`, `sapphirerapids`; on aarch64 the `-mcpu=native` name), so the same two commands serve every host and no source file names the hardware. `CRUCIBLE_PGO=use` refuses a profile from a different compiler, tier or flag set, and a function whose control flow changed after collection stops the build with `-Wcoverage-mismatch`. Collect again. The CMake block in the root `CMakeLists.txt` holds the flag rationale.

A release artifact is built with the `pgo-release` preset. It adds `CRUCIBLE_PGO_STRICT=ON`, which requires a profile collected at HEAD from a clean tree, and it builds no benches. The release process is: commit, `python3 utils/bin/loop pgo`, `cmake --preset pgo-release && cmake --build --preset pgo-release && ctest --preset pgo-release`, then archive `pgo/gcc-<version>/<tier>/` next to the artifact. The counters are an input of the binary. Every TU carries `CRUCIBLE_PGO_PROFILE` (tier, time, commit, tree state), and every bench report prints it as `pgo:`, so a number from a profiled build is never mistaken for a plain one. `ctest --preset pgo` is the proof that the profile-guided passes preserved every DetSafe result.

Alternative (continuous profiling from production runs): **AutoFDO** via `-fauto-profile=<profile.afdo>` fed from `perf record`. Same wins, no instrumented build.

### Per-deployment microarchitecture targeting

- **Local development**: `-march=native -mtune=native`. Exact features of the build machine.
- **Distribution / production**: the specific minimum microarch of the deployment fleet, declared in the build manifest. No project-wide default — the choice is deployment-local and documented alongside the fleet's hardware spec.
- **Single-target binaries only.** Crucible does not use `[[gnu::target_clones]]` or any other multi-target / function-multiversioning mechanism. Each binary is compiled for one ISA tier; fleets that span multiple microarchs ship multiple binaries (one per tier), not a single fat binary with runtime dispatch. This keeps icache pressure predictable, eliminates the indirect-jump-on-first-call cost, and means every hot function compiles to a single straight-line code path the optimizer fully sees through.

No single `-march=` default ships with Crucible. The build owner picks it for their fleet.

---

## IX. Concurrency Patterns

### The thread set

```
Foreground (hot):   records each op into TraceRing and MetaLog
Background (warm):  one pipeline thread, which starts four stage threads and joins them
  drain     pops batches of entries from TraceRing
  detect    finds the iteration boundaries
  build     builds the TraceGraph of an iteration
  publish   makes the RegionNode and its memory plan, and activates the region
```

A `BackgroundThread` stands in a frame (`with_background_thread`) or in the holder of the Vigil (`StartedBackgroundThread`). `start` of its `Stopped` handle (`include/crucible/BackgroundThread.h`, with its body in `src/BackgroundThread.cpp`) starts the pipeline thread. The pipeline gives each stage a thread of its own, and SPSC channels connect the stages. Each stage spins on its input channel. The build stage and the publish stage share no lock. Each one has a scratch arena of its own, and a message moves the parts of each region to the publish stage. `bench/baselines/<tier>/record_leaf.json` holds the measured cost of a foreground record on each hardware tier. The Vigil starts no other thread. The allocator starts one thread for the process at a take of 32 MiB or more, when it holds 256 MiB and the process has a second thread and two cores or more: the memory helper (`include/fixy/os/MemoryHelper.h`), which gives free memory back to the kernel. Apart from the pipeline and the helper, only the OS and OS-adjacent code (systemd, signal handlers) add threads. Background workers for parallel kernel compilation inside Mimic are planned.

### SPSC ring pattern

```cpp
template<typename T, size_t N>  // N power of 2
class SpscRing {
    alignas(64) std::atomic<uint64_t> head_{0};  // fg writes
    alignas(64) std::atomic<uint64_t> tail_{0};  // bg writes
    std::array<T, N> buffer_;                    // N = capacity
    static constexpr uint64_t MASK = N - 1;

public:
    // Producer side (fg thread)
    CRUCIBLE_HOT bool try_push(const T& item) {
        uint64_t h = head_.load(std::memory_order_relaxed);  // own variable
        uint64_t t = tail_.load(std::memory_order_acquire);   // cross-thread
        if (h - t >= N) [[unlikely]] return false;
        buffer_[h & MASK] = item;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }

    // Consumer side (bg thread)
    bool try_pop(T& item) {
        uint64_t t = tail_.load(std::memory_order_relaxed);  // own variable
        uint64_t h = head_.load(std::memory_order_acquire);   // cross-thread
        if (h == t) return false;
        item = buffer_[t & MASK];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }
};
```

Note: `relaxed` is OK for a thread reading its OWN atomic. Only cross-thread reads need `acquire`.

### Cross-thread shared state

| Object | Producer | Consumer | Sync |
|---|---|---|---|
| TraceRing entries | fg | bg | SPSC acquire/release |
| MetaLog entries | fg | bg | SPSC acquire/release |
| KernelCache slots (planned use) | bg | fg | CAS claim of the content hash, release publish, acquire read |
| RegionNode::compiled (planned use) | bg | fg | one release publish (`PublishOnce`), acquire read |
| Cipher warm writes (planned) | bg | peers | Raft commit (planned) |

Three rows describe planned use. `KernelCache` (`include/crucible/KernelCache.h`) has the synchronization of its row, but only tests and benches write or read its slots at this time. The one publish of `RegionNode::compiled` is in `add_branch`, which nothing calls, and no code reads the field. The Cipher has no replication and no Raft. A `Cipher` is not thread-safe, and one thread owns it. Only tests call `Vigil::persist`, which writes to the Cipher, and nothing calls `Vigil::load`.

### Async event waiting — the latency hierarchy

**The floor is ~10-40 ns on intra-socket, set by MESI.** Nothing is faster. Understanding why tells you when to spin and when not to.

#### Mechanism

```
Producer core                           Consumer core
─────────────                           ─────────────
  store(1, release)                       while (load(acquire) == 0)
                                              pause()
  │                                         │
  ▼                                         ▼
  Store buffer → L1 (Modified)            L1 has line in Shared state
  │                                       load returns 0 from L1 (~1 ns)
  ▼
  RFO invalidation via
  ring/mesh interconnect ─────────────→  Line transitions Shared → Invalid
  │                                       │
  │                                       Next load misses L1
  │                                       │
  ▼                                       ▼
  Line state = Modified                   Query L3 / peer L1-L2
                                          ◄───── Line forwarded (Exclusive → Shared)
                                          │
                                          Line now in Shared state, value = 1
                                          Load returns 1

  Total wall-clock: ~10-40 ns intra-socket (L3 ring latency)
                    ~30-100 ns cross-socket (UPI/QPI hop)
```

No kernel. No syscall. No context switch. Just transistors talking to transistors through the cache-coherence fabric.

#### Latency hierarchy

| Technique | Latency | Power | Use case |
|---|---|---|---|
| `load(acquire)` + `_mm_pause` | **10-40 ns** intra-socket, 30-100 ns cross-socket | High (core busy) | **Hot-path signal from imminent event — our default** |
| Same + exponential backoff | 10 ns – 1 μs | Moderate | Unknown-delay signal; rare in Crucible |
| `UMWAIT` (WAITPKG, C0.1/C0.2) | ~100-500 ns + wait time | Low | Power-aware; expected wait 1-100 μs. Not applicable on our hot path |
| `std::atomic::wait/notify` | 1-5 μs (maps to futex on Linux) | Low | BANNED on hot path |
| `futex(FUTEX_WAIT)` | 1-5 μs | Low | BANNED on hot path |
| `pthread_cond_wait` | 3-10 μs | Low | BANNED on hot path |
| `poll` / `epoll_wait` | 5-20 μs | Low | BANNED on hot path |

**Rule:** if the expected wait is under ~1 μs, spinning wins outright. If it's over ~100 μs, UMWAIT wins on power but we don't have waits that long on a well-designed hot path. In between (1-100 μs), the architecture is wrong — pipeline the work, don't wait.

#### Why `_mm_pause()` matters

PAUSE adds no latency. It hints SMT spinning (sibling HT gets more issue bandwidth), reduces memory-order-violation pipeline flush on loop exit, lowers power, and on Skylake+ is ~140 cycles (~40 ns at 3.5 GHz) acting as natural backoff. Pre-Skylake ~10 cycles — Skylake stretched it for fairer SMT. ARM: `yield` (SEV/WFE is for sleep-wait, too slow).

#### Store-side discipline

Fast spin-wait requires equally fast signal delivery.

- x86 (TSO): aligned `store(release)` is one `MOV` — no fence. `compare_exchange` is `LOCK CMPXCHG` — 15-25 ns (drains store buffer + full MESI round-trip).
- ARM (weakly-ordered): `store(release)` emits `STLR`, 1-2 cycles.
- `atomic_thread_fence(release)` is free on x86, emits `DMB ISH` on ARM.
- Never put atomic ops in tight producer loops — batch.

#### Producer-side false sharing — the 40× trap

If the producer's head_ counter and the consumer's tail_ counter share a cache line, every store on one side invalidates the other's read. Ping-pong. 40× latency penalty:

```cpp
// ✗ WRONG — both atomics on one line, cross-thread ping-pong
struct Ring {
    std::atomic<uint64_t> head_;     // 8 B
    std::atomic<uint64_t> tail_;     // 8 B, SAME CACHE LINE
    // ...
};

// ✓ CORRECT — each atomic isolated on its own cache line
struct Ring {
    alignas(64) std::atomic<uint64_t> head_;  // fg writes, bg reads
    alignas(64) std::atomic<uint64_t> tail_;  // bg writes, fg reads
    // ... buffer after
};
```

The `alignas(64)` is not decoration. It turns a 40× slowdown into optimal throughput. Same discipline applies to EVERY cross-thread atomic.

#### `std::atomic_ref` for element-wise atomic access

For atomic CAS on an element of a plain array, without the per-element cost of `std::atomic<T>`, use `std::atomic_ref`. No file in the tree uses it at this time, and the KernelCache slots hold `std::atomic` fields. This example shows the pattern:

```cpp
uint64_t slots[N];                             // plain array, one cache line per slot

// Atomic CAS on one slot without making every slot atomic
std::atomic_ref<uint64_t> slot_ref{slots[idx]};
slot_ref.compare_exchange_strong(expected, desired, std::memory_order_acq_rel);
```

Requires alignment: `alignof(T) >= std::atomic_ref<T>::required_alignment` — usually `alignof(T)`, but AVOID spanning cache lines for 16-byte atomics.

#### Compiler barriers — ordering without runtime cost

Sometimes you need ordering without any hardware operation:

```cpp
asm volatile("" ::: "memory");                 // compiler barrier: don't reorder across this
std::atomic_signal_fence(std::memory_order_seq_cst);  // same, portable
```

Use when:
- Preventing the optimizer from hoisting/sinking ops around a measurement point (benchmarks).
- Ensuring a non-atomic write is committed before signaling (together with an atomic release on a separate variable).

Zero machine cost. Just blocks the optimizer.

#### The bottom line

30 ns is the physical floor for cross-core wait; the SPSC ring hits it. "Lower" claims are single-threaded, same-thread store-buffer read-after-write (~1 ns, not cross-thread), or cooked warm-L1 benchmarks. >50 ns per signal on hot path = something wrong: false sharing, a LOCK-prefixed fence, NUMA-remote memory, or a disguised kernel call. Diagnose with `perf stat` on cache events + `perf c2c`.

### Permission discipline — CSL-typed concurrency

The TraceRing between the foreground and the drain stage is the *floor* of concurrency in Crucible. It is also the easy case: one fg producer, one bg consumer, one SPSC ring. Beyond that — the background pipeline, multi-reader snapshots, and the planned kernel compile pools and sharded dispatch — the discipline must scale, and "scale" means the type system has to do the bookkeeping the human stops doing.

Crucible encodes **Concurrent Separation Logic** (O'Hearn 2007) as a family of zero-cost C++ types. The discipline is mechanical: tokens prove ownership at the type level; the compiler enforces who can call what. The runtime cost is exactly the underlying primitive's cost (SpscRing acquire/release, AtomicSnapshot seqlock, etc.) — no extra mutex, no extra CAS, because the type system already proved the access pattern is sound.

#### The CSL → C++ mapping

| CSL concept | C++ encoding | File | When to use |
|---|---|---|---|
| Separating conjunction `*` | `mint_permission_split<L,R>(Permission<In>&&)` | `foundation/permissions/Permission.h` | Splitting a region into disjoint subregions |
| Frame rule | Linearity (move-only `Permission<Tag>`) | `foundation/permissions/Permission.h` | Every exclusive ownership claim |
| Parallel composition rule | `mint_permission_fork<Children...>(ctx, parent, callables...)` | `fixy/concurrent/PermissionFork.h` | Spawning N threads with disjoint sub-permissions |
| Fractional permissions `e ↦_p v` | `SharedPermission<Tag>` + `SharedPermissionPool` (atomic refcount) | `foundation/permissions/SharedPermission.h` | Multi-reader / single-writer with mode upgrade |
| Lifetime-bound borrow | `with_read_view(source, body)` gives the body a `ReadView<Tag, Brand> const&` of the brand of the source. `mint_read_loan` parks the token while a `ReadLoan` travels | `foundation/permissions/ReadView.h` | Scoped read borrow: the view exists only for the body's call |
| Resource invariants (Brookes) | DEFERRED — needs `LockedResource<T, Inv>` | (future) | Mutex-protected shared state |
| Logical atomicity (TaDA) | Implicit — every consume-and-return cycle | (free) | All Permission-typed operations |

`permission_row_t<Tag>` binds CSL ownership to Met(X) effect rows. A tag
gets its row from one of three sources: an edge in
`foundation::permissions::permission_rows`, a `using permission_row = Row<...>;`
member, or the row of its `parent_type`. A tag with no row has no mint. A tag
with a non-empty row needs a context that admits the row at each mint and
transfer (`mint_permission_root(ctx)`, the split and combine mints,
`mint_permission_share`, `admit_permission`, `SharedPermissionPool::lend` and
`try_upgrade`, and `mint_permission_fork`). The forms without a context work
only for a tag whose row is `Row<>`. Canonical row-bearing tags:
`DiskSpilledRegionTag -> Row<IO, Block>`, `HugePageTag -> Row<IO>`,
`MmapRegionTag -> Row<IO>`, `GpuMemoryTag -> Row<Alloc>`,
`NetworkBufferTag -> Row<IO>`.

#### "Just right amount of concurrency" — the cache-tier rule

Parallelism only wins when memory bandwidth is the bottleneck. When the working set is L1/L2-resident, adding cores adds nothing but cache-line ping-pong, instruction-cache cold misses, and TLB shootdowns — strictly worse than a single core that already has the data hot. When the working set lives in L3 or DRAM, memory latency is the bottleneck and adding cores adds independent cache hierarchies (each thread's L1/L2 preloads its share) plus parallel memory-controller channels.

The decision rule (`fixy::concurrent::ParallelismRule::recommend` in `include/fixy/concurrent/ParallelismRule.h`):

| Working set | Decision | Reason |
|---|---|---|
| `≤ L1d per core` | **SEQUENTIAL** | Already hot in one core's L1; threading thrashes |
| `≤ L2 per core` | **SEQUENTIAL** | L2 is private; thread #2 cold-misses everything |
| `≤ L3 of one instance` | **PARALLEL = min(CPUs of the largest L3 group, usable CPUs, 4)**, NUMA-local | The CPUs of one L3 instance share its bandwidth |
| `> L3` (DRAM-bound) | **PARALLEL = min(usable CPUs, ws / L2 per core)**, NUMA spread on a host with more than one node | Memory-channel-bound; scale until channels saturate |

The working set is the saturated sum of the read and written bytes. The factor rounds down to the ladder 1, 2, 4, 8, 16, so no factor is more than 16. "Usable CPUs" is the CPU count of the process: the count of the affinity mask of the thread group leader when the library loads. A launcher mask or a cpuset can make it smaller than the host count, and a later pin of a thread does not change it. No code reads a CPU quota of a cgroup. The L3 size is the size of one L3 instance, such as the L3 of one chiplet, and not the L3 of a socket. The rule reads no per-item time and no caller hint. A caller that wants parallelism for expensive compute over cheap data is outside the rule and dispatches directly.

The promise: **never regresses**. If the rule says sequential, parallel must not be measurably faster (within 5%, measured by `bench/bench_no_regression.cpp`). If it says parallel, the speedup must justify the sync cost.

`fixy::topology::Topology` (`include/fixy/os/Topology.h`) probes the cache sizes, the core counts and the NUMA nodes from sysfs one time. `fixy::spawn::mint_parallel_for` (`include/fixy/concurrent/Spawn.h`) asks the rule for a decision on each call. A sequential decision runs every shard on the calling thread. A parallel decision starts no more threads than its factor. When the thread door starts no worker, each shard runs on the calling thread. The NUMA policy of a decision is an intent, and no dispatcher binds the workers to a node. `fixy::spawn::mint_spawn` chooses between `mint_permission_fork_inline` and `mint_permission_fork` from the same rule.

#### Decision matrix — which Permission primitive

```
Need exclusive single-thread ownership?
    → Permission<Tag>                       (linear, move-only, sizeof = 1)

Need shared-read scoped to a function call (lifetime fits inside the caller's stack)?
    → with_read_view(std::move(source), body)  (the body gets a ReadView<Tag, Brand> const& of the
                                             brand of the source. No code can copy, move or store
                                             the view, and the caller gets the source again after
                                             the body. foundation/permissions/ReadView.h)

Need shared-read across threads (lifetime escapes)?
    → SharedPermission<Tag> via SharedPermissionPool::lend()
                                            (RAII guard, atomic refcount, mode upgrade via try_upgrade)

Need structured fork-join (split parent → N children → rejoin)?
    → mint_permission_fork<Children...>(ctx, parent, callables...)
                                            (CSL parallel rule, fixy/concurrent/PermissionFork.h:
                                             one thread for each child, joined in the call)

Need one writer that publishes the latest value to many readers?
    → SwmrSession<T, WriterTag, ReaderTag, ReaderBrand, WriterBrand>
                                            (fixy/channels/SwmrSession.h, over AtomicSnapshot)

Need a queue from one or many producers to one consumer?
    → PermissionedSpscChannel<T, Capacity, UserTag, Brand> / PermissionedMpscChannel<T, Capacity, UserTag, Brand>
                                            (fixy/concurrent/, typed sessions via mint_substrate_session of
                                             fixy/channels/;
                                             Brand is the brand of the root site, and spsc_channel_t /
                                             mpsc_channel_t read it off the root type)
```

#### Anti-patterns (review-rejected)

- **Storing `Permission<Tag>` in a long-lived struct field** that is shared between threads. Defeats linearity — the struct may be aliased and the type system can't see it. Permissions belong in handles (Pinned), thread-local stacks, or function parameters.
- **Passing `SharedPermission` by value across functions** without lifetime context. Lifetime gets confusing fast. Prefer `ReadView<Tag>` for scoped borrows; use `SharedPermissionGuard` (RAII) when crossing thread boundaries.
- **Manually spawning `std::jthread` with a Permission inside** instead of using `mint_permission_fork`. Bypasses the CSL parallel-rule encoding and skips static verification of the split relation `SplitsInto`. Use `mint_permission_fork` and let the type system check.
- **Parallelizing a workload smaller than L2** without explicit override. `ParallelismRule` keeps it sequential. A bypass almost always regresses (icache cold, MESI ping-pong, TLB shootdowns).
- **`new`-allocating a Permission or ReadView**. Heap allocation defeats the lifetime contract. `ReadView`, `Permission` and `SharedPermissionGuard` delete their class `operator new` and `operator delete`, so `new`, `std::make_unique` and `std::unique_ptr` refuse them. A global `::new` and a standard allocator, as in `std::make_shared` or `std::vector`, do not use those functions, and review is the only gate for them. Stack only.

#### Composition rules

- `Permission<Tag>` IS already linear → wrapping in `Linear<Permission>` is redundant, and a `static_assert` on `is_already_linear_v` in `fixy/Qtt.h` refuses it.
- Handles holding a `Permission` should be `Pinned` — the handle's existence is the proof of permission; moving the handle would break the proof.
- Use `[[no_unique_address]] Permission<Tag>` on handle members — collapses to 0 bytes via EBO.
- `SharedPermissionGuard` is move-only RAII → do NOT also wrap in `Linear<>`.
- `SharedPermissionPool` is `Pinned` — the atomic refcount IS the channel identity.
- `PermissionedSpscChannel` / `PermissionedMpscChannel` / `SwmrSession` are all `Pinned` for the same reason — the underlying primitive's atomics ARE the channel.

---

## X. Footgun Catalog

Organized by category. Each has a remediation.

### Lifetime / ownership

| Footgun | Remediation |
|---|---|
| `return std::move(local)` — defeats NRVO | `-Werror=pessimizing-move -Werror=redundant-move` |
| `std::move` from `const` — silent copy | `-Werror=pessimizing-move` |
| Use-after-move | `-fanalyzer`; moved-from only destroyed or reassigned |
| Reference member in struct | Pointer instead; reference breaks ctor/copy |
| Dangling `string_view`/`span` return | `-Werror=dangling-reference -Werror=return-local-addr` |
| Implicit capture-by-reference in escape lambda | Capture by value or explicit pointer |
| Iterator invalidation during mutation | Never mutate while iterating; collect + apply |
| Pointer into arena after arena reset | Generation counter on arena in debug; ASan catches |
| Self-copy not guarded | Non-trivial copies = `delete`; trivial types fine |

The life of an object chooses the place of its storage:

| Life of the object | Place | Door |
|---|---|---|
| It fits the frame and ends with it | A value in the frame | Its constructor |
| It is one of many small objects, and it ends on its own thread inside one call, at a time of its own | A `LocalBox` in a heap scope | `mint_box<T>(scope.place(), ...)` inside `mint_heap_scope` (`fixy/HeapScope.h`) |
| It leaves the call, or it goes to another thread | A `Box` | `mint_box<T>(alloc, ...)` (`fixy/Core.h`) |
| It ends together with many others, and its end runs no code | An arena | `BumpArena` (`fixy/Core.h`) or `EpochArena` (`fixy/EpochArena.h`) |
| It has some owners, and no type can tell which one ends last | An arena that ends with its last share | `make` of a `SharedArena` (`fixy/SharedArena.h`) |

`test/fixy/test_heap_scope_use.cpp` holds an example of a heap scope.

### Object model

| Footgun | Remediation |
|---|---|
| Slicing (`Base b = derived`) | No copyable polymorphic types (we have no `virtual`) |
| Implicit shallow copy of pointer members | `-Werror=deprecated-copy -Werror=deprecated-copy-dtor`; explicit `= default` or `= delete("reason")` |
| Most vexing parse | Uniform init: `Widget w{};` always |
| ADL surprises | Qualify `std::` calls; prefer hidden friends for customization |
| Hidden virtual override typo | `-Werror=suggest-override`; `override` keyword mandatory |

### Numeric

| Footgun | Remediation |
|---|---|
| `uint16_t + uint16_t → int` promotion | `-Werror=conversion -Werror=sign-conversion -Werror=arith-conversion` |
| `for (size_t i = n-1; i >= 0; --i)` infinite loop | `-Werror=type-limits`; idiom `while (i-- > 0)` |
| Left shift of negative signed | Unsigned bitwise or `std::rotl`; UBSan |
| Shift ≥ bitwidth | UBSan `shift-exponent` |
| Float `==` | `-Werror=float-equal`; `std::abs(a-b) < eps` or bit compare |
| `NaN` compare silently false | Explicit `std::isnan()` check |
| `size_t` vs `ptrdiff_t` mix | `-Werror=sign-conversion` |
| Signed overflow at non-sat site | `-fno-strict-overflow` + `-fsanitize=signed-integer-overflow` in CI |

### Concurrency

| Footgun | Remediation |
|---|---|
| Data race on non-atomic | `-fsanitize=thread` in CI |
| `std::thread` destructor without join | `std::jthread` (auto-joins) |
| `std::atomic<T>` for non-lock-free T | `static_assert(std::atomic<T>::is_always_lock_free)` |
| Torn read on oversize atomic | same assert |
| Relaxed atomics | acquire/release discipline + code review |
| `std::shared_mutex` | Banned; use SPSC or lock-free CAS |
| `volatile` for atomicity | `std::atomic` only |

### Template / metaprogramming

| Footgun | Remediation |
|---|---|
| O(N²) variadic recursion | Fold expressions + pack indexing (C++26) |
| Deep SFINAE | Concepts (C++20) |
| Forwarding-ref ambiguity | Constrain with concepts |
| `decltype(x)` vs `decltype((x))` | Prefer `std::remove_reference_t<decltype(x)>` |

### Library

| Footgun | Remediation |
|---|---|
| `std::function` heap + indirect | `std::function_ref` or templated `auto&&` |
| `std::regex` slow / throws | Handrolled parser or skip |
| `std::async` thread launch | Explicit `std::jthread` with captured work |
| `std::endl` flush | `'\n'` |
| `std::vector<bool>` proxy | `std::bitset<N>` or custom |
| `std::rand` global | Philox |

### Preprocessor / build

| Footgun | Remediation |
|---|---|
| Macro name collision | `CRUCIBLE_` prefix; `#undef` if absolutely necessary |
| ODR violation | Every header self-contained; `inline` variables for constants |
| Static init order fiasco | No dynamic-init globals; `constexpr` / `constinit` only |
| Singleton static-local guard atomic | Explicit init from `main` / `Keeper::init` |
| Header include order sensitivity | Every header compiles standalone; IWYU discipline |

---

## XI. Canonical Patterns

### Strong ID

```cpp
#define CRUCIBLE_STRONG_ID(Name) \
    struct Name { \
        uint32_t value_ = UINT32_MAX; \
        constexpr Name() = default; \
        explicit constexpr Name(uint32_t v) noexcept : value_{v} {} \
        constexpr uint32_t raw() const noexcept { return value_; } \
        constexpr bool is_none() const noexcept { return value_ == UINT32_MAX; } \
        static constexpr Name none() noexcept { return Name{UINT32_MAX}; } \
        auto operator<=>(const Name&) const = default; \
    }
```

### NSDMI struct with strong IDs

```cpp
struct alignas(32) TraceEntry {
    OpIndex     op_idx;                           // default = none()
    SchemaHash  schema_hash;                      // default = 0
    ShapeHash   shape_hash;                       // default = 0
    MetaIndex   meta_head;                        // default = none()
    ScopeHash   scope_hash;                       // default = 0
    uint8_t     op_flags  = 0;
    uint8_t     pad[3]{};                         // explicit zero-init
};
static_assert(sizeof(TraceEntry) == 32);
```

### Arena allocation

```cpp
// include/foundation/core/BumpArena.h.  The arena ends no object, so
// CanMakeInArena asks for a trivially destructible T that builds with no throw.
template <class T, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND, class Marker,
          class... Args>
    requires(sizeof...(Refused) == 0 && CanMakeInArena<T, Marker, Args...>)
[[nodiscard]] Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>> make(Marker /*allocation*/,
                                                                           Args&&... args) & noexcept {
    T* const object = ::new(bump_(sizeof(T), alignof(T))) T(static_cast<Args&&>(args)...);
    return ArenaRefDoor::lend_<Fresh>(*object);
}
```

### Contract on boundary, bare on hot path

```cpp
// Boundary: contract-checked.  The checks are statements of the body, because
// each build rejects a pre or post specifier (§XII).
fixy::Result<PlanId, Error> submit_plan(PlanId id, fixy::View<const PatchValue> patches) {
    CRUCIBLE_PRE(!id.is_none());
    CRUCIBLE_PRE(patches.walk().all_of(valid_patch));
    fixy::Result<PlanId, Error> result = runtime::submit_plan_inner(id, patches);
    CRUCIBLE_POST(result, !result.is_ok_and([](PlanId const& plan) noexcept { return plan.is_none(); }));
    return result;
}

// Hot path: no contracts (compiled with contract-semantic=ignore)
CRUCIBLE_HOT void submit_plan_inner(...) {
    // Guaranteed by caller; zero runtime check.
}
```

### SPSC ring hot path

```cpp
CRUCIBLE_HOT bool try_push(const TraceEntry& entry) noexcept {
    uint64_t h = head_.load(std::memory_order_relaxed);  // own variable
    uint64_t t = tail_.load(std::memory_order_acquire);   // cross-thread
    if ((h - t) >= CAPACITY) [[unlikely]] return false;
    buffer_[h & MASK] = entry;
    head_.store(h + 1, std::memory_order_release);
    return true;
}
```

### Reflection-generated hash (GCC 16 only)

```cpp
// include/foundation/core/Protocol.h.  fixy::hash of a class that carries
// derive_protocol folds each base and then each member, each at its offset in
// the image of the class.  The fold of the bytes is the fold of foldhash-f.
template <std::size_t Offset, class T, std::size_t... Bases, std::size_t... Members>
constexpr void hash_parts_([[maybe_unused]] HashState& state, [[maybe_unused]] T const& object,
                           std::index_sequence<Bases...> /*bases*/,
                           std::index_sequence<Members...> /*members*/) noexcept {
    [[maybe_unused]] constexpr std::meta::info type = ^^T;
    (detail::hash_part_<Offset + base_image_offset_at(type, Bases)>(state, detail::base_at_<Bases>(object)), ...);
    (detail::hash_part_<Offset + member_image_offset_at(type, Members)>(state, detail::member_at_<Members>(object)),
     ...);
}
```

### Hot loop with all the hints

```cpp
CRUCIBLE_HOT void scan(
    const TraceEntry* __restrict__ in,
    uint64_t*         __restrict__ out,
    size_t n
) noexcept {
    in  = static_cast<const TraceEntry*>(__builtin_assume_aligned(in, 64));
    out = static_cast<uint64_t*>       (__builtin_assume_aligned(out, 64));
    [[assume(n > 0 && n % 8 == 0)]];

    for (size_t i = 0; i < n; ++i) {
        out[i] = in[i].schema_hash.raw();
    }
}
// GCC 16 emits clean AVX-512 strided load + store, no bounds churn.
```

---

## XII. Error Handling and Debug Assertions

No code of the tree throws through `__cxa_throw`. Each C++ unit other than a unit that includes the headers of PyTorch compiles with `-fno-exceptions` (§V), and every error path is one of the three tiers below. The ci_guard test `guard_artifact_symbols` (`guard check --rule artifact-symbols`, `utils/assay/guard/engines/elf/artifact_symbols.py`) reads each static library that the root `CMakeLists.txt` defines. It finds them in the code model of the CMake file API, so a new library joins with no edit. It fails when a library references `__cxa_throw` or `__cxa_rethrow` in a function that a link can keep. It admits a throw of `std::bad_alloc` or `std::bad_array_new_length`, and their two throw helpers, the failure of an allocation inside libstdc++, which ends the process as an exhausted memory does. A row `throw` of `utils/ledgers/artifact-symbols.txt` admits each other throw that a library header makes, with its reason. A container or a view of the standard library also throws inside libstdc++, through a throw helper: a function of the scope `std` with a name that starts with `__throw_`, such as `std::__throw_length_error`. In the base libraries foundation and fixy, each reference to a throw helper is a throw, and only a row `throw` with its reason admits it. Each other library holds a count of its references to each helper in one row of the ledger, the largest count of the builds, and the count can only fall. The test reads no shared library, no test executable and not the vessel. Three tiers of error response:

| Class | Mechanism | Runtime cost | Example |
|---|---|---|---|
| **Impossible** (contract violation) | `CRUCIBLE_PRE` / `CRUCIBLE_POST` / `contract_assert` | Debug and Release do the check, and both end the process, because the handler aborts. Its cost is 0 ns only in a TU that takes `CRUCIBLE_CONTRACT_IGNORE_OPTIONS` | Null pointer, OOB index, invariant violation |
| **Expected-but-rare** | a return value of type `fixy::Result<T, E>` (`foundation::core::Result` in the base) | ~1 ns (one branch on the tag of the `Result`) | Parse error, shape out of bucket, peer timeout |
| **Catastrophic** | `fixy::fatal("reason")` of the Report family (`foundation::core::fatal` in the base). It writes the text and the place of the call, and it ends the process | — | OOM, hardware fault, corrupt state, FLR failure |

### Contract semantics per TU

The semantic is set by the build system, never in the source. Debug gets the
compiler default `enforce`. Release gets `observe`, which evaluates the clause
and reports through `handle_contract_violation`. The `verify` preset sets
`CRUCIBLE_VERIFY`, and its Release build gets `enforce`. A translation unit
leaves that policy only through `CRUCIBLE_CONTRACT_IGNORE_OPTIONS`, in one of
two ways:

- SECTION 6b at the foot of `CMakeLists.txt` applies it to the four bench TUs
  in `CRUCIBLE_CONTRACT_IGNORE_TUS`, and only in a Release build with
  `CRUCIBLE_BENCH`.
- `crucible_contract_ignore_target()` of `cmake/ContractSemantic.cmake`
  applies it to three test targets in every build. In
  `test/foundation/CMakeLists.txt`, `test_pre_post_cost` measures the ignore
  arm of `CRUCIBLE_PRE`, and `test_swiss_table_buffer_ignore` shows that the
  capacity check and the size check of the Swiss table buffer still abort when
  no contract clause checks. In `test/CMakeLists.txt`,
  `test_crucible_context_migration_ignore` runs the tests of its source file
  under the ignore semantic.

`observe` does not mean the program keeps running. P2900 says the handler returns
and execution resumes, but this project's `handle_contract_violation`
(`src/foundation/ContractHandler.cpp`) is `[[gnu::weak, noreturn]]` and ends in
the abort door `foundation::os::abort_process()` (§XXII "The doors (R4, R5)").
A Release binary therefore checks and dies. The handler is weak,
so a program that wants true log-and-continue overrides it with a returning
definition — that is a production failure-policy decision, not a build flag.
Only `src/foundation/ContractHandler.cpp` can use the name
`std::contracts::contract_violation` (the audit table of §XXII). An override of
the weak handler in a different file needs a base door first.

```cmake
# CMakeLists.txt SECTION 6 — Release default, INTERFACE on the crucible_dialect target,
# for each consumer without the property CRUCIBLE_CONTRACT_IGNORE
-fcontract-evaluation-semantic=observe

# CMakeLists.txt SECTION 6b — the opt-out list, one line per exempt TU
set_source_files_properties(${CRUCIBLE_CONTRACT_IGNORE_TUS}
  DIRECTORY bench
  PROPERTIES COMPILE_OPTIONS "${CRUCIBLE_CONTRACT_IGNORE_OPTIONS}")
```

In SECTION 6b, the mechanism is the source-file property `COMPILE_OPTIONS`.
CMake puts it last on the compile line, and GCC uses the last
`-fcontract-evaluation-semantic` that it reads. The options of a target come
before the usage requirements of the targets that it links, so they cannot
change the semantic of `crucible_dialect`. `crucible_contract_ignore_target()`
gives the target the property `CRUCIBLE_CONTRACT_IGNORE`, and SECTION 6 gives no
semantic flag to a target with that property. The configure step rejects a
target whose options hold the ignore flag without that property. The rule
`contract-semantic` of the quarantine plugin (`utils/tools/quarantine/unit.cpp`)
reads the semantic and the define `CRUCIBLE_CONTRACT_SEMANTIC_IGNORE` of each unit.
A unit whose semantic does not agree with the define is a compile error in each
build.

Do NOT use `#pragma GCC contract_evaluation_semantic`. No file in `include/` or
`src/` uses it, and it cannot work for this tree. The hot path is header-only,
and a pragma inside a header would silence that header's cold callers along with
its hot ones.

`CRUCIBLE_PRE` and `CRUCIBLE_POST` (`foundation/contracts/Pre.h`, `Post.h`) obey
the same semantic. Their runtime arm is a `contract_assert`, and a Release
library does their check as Debug does. `NDEBUG` has no effect on them.

A translation unit outside that policy gets `CRUCIBLE_CONTRACT_IGNORE_OPTIONS`
from `cmake/ContractSemantic.cmake`. The list sets the flag and the define
`CRUCIBLE_CONTRACT_SEMANTIC_IGNORE`, because GCC gives no macro for the
semantic. With the define, the two macros keep only their consteval trap and
their `[[assume]]` hint. The configure step rejects a target or a source file
that has one item of the list without the other.

`CRUCIBLE_FATAL_INVARIANT` does its check in every mode, and the semantic has
no effect on it. No check macro of the base reads `NDEBUG`.

Test executables compile with `-UNDEBUG` (`test/CMakeLists.txt`,
`test/foundation/CMakeLists.txt`, `test/fixy/CMakeLists.txt`). So a check that
a header keys on `NDEBUG` is armed in a Release test binary and is not armed in
a Release library or vessel binary.

### The canonical `Result` flow

```cpp
enum class CompileError : std::uint8_t {
    SchemaHashMismatch,
    ShapeOutOfBucket,
    RecipeNotInFleet,
    BackendCompileFailed,
    BudgetExceeded,
};

[[nodiscard]] fixy::Result<CompiledKernel, CompileError>
compile_kernel(::foundation::effects::Bg const& bg, fixy::BumpArena& arena,
               const KernelNode& k, const TargetCaps& caps)
{
    CRUCIBLE_PRE(k.recipe != nullptr);
    CRUCIBLE_PRE(k.tile != nullptr);
    if (!fleet_supports(k.recipe, caps)) [[unlikely]]
        return fixy::err(CompileError::RecipeNotInFleet);
    // ...
    return CompiledKernel{ ... };
}

// Caller: the match takes one arm for the value and one arm for the error.
// A call with one arm does not compile.  Each caller must handle the error.
return compile_kernel(bg, arena, node, caps).match(
    [&](CompiledKernel kernel) { return launch(kernel); },
    [&](CompileError error) {
        log_compile_failure(error, node);
        return fall_back_to_reference_eager(node);
    });
```

A `Result` is a union and a tag. Its error is a scoped enum, a class of at most 16 bytes whose copy, move and end are those of its bytes, or a linear class that gives a resource back to the caller of a failed operation. Such a class can have the user-provided assignment of a byte seal, as a `Ref` has. An error that copies never allocates. The type is `[[nodiscard]]`, and it has no heap memory and no exception table. The other operations of a `Result` are `is_ok()`, `is_err()`, `ok()`, `err()`, `value_or()` and `expect(reason)`, the fatal unwrap (`include/foundation/core/Choice.h`).

### The three check forms

```cpp
// ── CRUCIBLE_FATAL_INVARIANT ───────────────────────────────────
// A fact in the middle of a body that correct code always holds.
// It checks in each build, under NDEBUG and under each contract
// semantic, so it gives the optimizer no assumption. A false
// predicate calls foundation::detail::fail_invariant, a cold
// noreturn helper. include/foundation/Platform.h declares it, and
// src/foundation/Platform.cpp holds its body. The helper reads the
// tracer one time through the file door of the base: with no debugger
// it writes the predicate through the Report sink, and with a
// debugger it traps. Then it calls abort. The
// foundation::detail stand-ins exist because libstdc++ 16 declares
// <debugging> and ships no definition for it.
#define CRUCIBLE_FATAL_INVARIANT(cond)                                                          \
    do {                                                                                        \
        if (!(cond)) [[unlikely]] {                                                             \
            ::foundation::detail::fail_invariant("fatal invariant", #cond, __FILE__, __LINE__); \
        }                                                                                       \
    } while (0)

// ── CRUCIBLE_PRE / CRUCIBLE_POST ───────────────────────────────
// Boundary pre/postcondition that fires at consteval AND runtime,
// regardless of return-type shape or whether the predicate
// references `this->` members. Closes the GCC 16.1.1 consteval-
// bypass hole that vanilla P2900 `pre()` / `post (r:...)` leave
// for foldable-bodied functions whose predicates touch class
// members through `this->` (silently bypassed at consteval).
//
// The runtime arm is a
// contract_assert, and it obeys the contract semantic of the
// translation unit. Under the ignore semantic the clause becomes
// [[assume(cond)]] for the optimizer. Under static_assert/consteval it
// triggers __builtin_trap(), which is not constexpr and stops the
// surrounding consteval call.
//
// GCC 16 also does not keep the pre or post specifier of a template
// in a header unit or in a precompiled header. So the tree has no
// specifier, and each build rejects one (below).
#define CRUCIBLE_PRE(cond)         /* see foundation/contracts/Pre.h */
#define CRUCIBLE_POST(retvar, cond) /* see foundation/contracts/Post.h */
```

**When to use which:**
- `CRUCIBLE_FATAL_INVARIANT` — a fact in the middle of a body, such as the state that a load or a call gave. It checks in each build, also in a unit with the ignore semantic. Use it in place of `CRUCIBLE_PRE` for a check that must hold under the ignore semantic, and for a check after a test that the optimizer can fold it into, such as a switch on the same kind. GCC 16 folds the plain branch of this macro there, and it keeps the test of a `contract_assert`.
- `fatal("reason")` — a state from which the process cannot continue.
- A raw `contract_assert` stays only where a stated reason needs it, with a comment on the line before it.
- `CRUCIBLE_PRE` / `CRUCIBLE_POST` — each precondition and each postcondition of a function. `CRUCIBLE_PRE` is a statement at the start of the body, and `CRUCIBLE_POST` is a statement before each return. The decide-catalog predicates and the dual-side audit of pre and post use this rail.

**The contract rule.** A P2900 `pre` or `post` specifier on a function declaration is a compile error in each build. `utils/tools/quarantine/contract.cpp` holds the rule, and the quarantine plugin of that directory applies it in each mode. `utils/tools/quarantine/Quarantine.cmake` builds the plugin at configure time and loads it into each C++ compile of the tree. The rule applies to each file under the source root, also to `include/foundation/` and `include/fixy/`. The error names `CRUCIBLE_PRE` or `CRUCIBLE_POST`, and two notes give the reasons and the opt-out region. A test of the specifier itself puts the specifier in a `CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE: reason")` region of `include/foundation/Quarantine.h` (§XXII, R7). Only the plants `utils/plants/contract-specifier/plant-contracts/` and `control-contract-names/` of the plugin use the region for this rule. `cmake/probes/contract_cache.cpp` holds a specifier, because it is a probe of a compiler fix to the specifier, and `execute_process` compiles it without the plugin. The fixtures `neg_contract_specifier_pre`, `neg_contract_specifier_post` and `neg_contract_specifier_template_member` show the error, and the witness of the rule (the test `guard_contract_specifier_witness`) holds each form of the specifier. The fixture driver keeps the plugin in the compile of each fixture, and the error of this rule is no finding, so the regexes of the three fixtures read it (§XXII "The ratchet"). The plugin cannot see a specifier in a preprocessor arm that the unit does not compile, or on a member function of a local class in a template when the class declares the function and does not define it. The rule `contract-form` (`utils/assay/guard/engines/tsast/contract_form.py`, the test `guard_contract_form`) reads the parse tree of each tracked C++ file, so it finds these specifiers and a specifier in a file that no build compiles. `utils/ledgers/contract-form.txt` admits the files whose subject is the specifier, and the ledger only shrinks. The parse tree does not show a specifier that a macro spells, and the plugin finds that one.

#### VC discharge framing — three layers stack

`CRUCIBLE_PRE` / `CRUCIBLE_POST` are the production-level discharge mechanism for verification conditions (VCs) that the type system cannot statically prove. Three layers stack from cheapest to most expensive:

1. **Type-level proof (always-discharge):** `Refined<bounded_above<8>, uint8_t>` proves at construction that the wrapped value is in [0, 8]. Downstream functions that take `Refined<...>` need NO `CRUCIBLE_PRE` — the type IS the proof. Cheapest, most preferred form.
2. **Named predicate cite (catalog discharge):** `CRUCIBLE_PRE(decide::in_range<uint8_t>(idx, 0, 7))` names one of the 11 predicates in `include/foundation/contracts/Decide.h`, in namespace `foundation::decide`. A search finds each name. When a subsequent change lifts `idx` to `Refined`, that change goes through the predicate name one time.
3. **Anonymous predicate (one-off discharge):** `CRUCIBLE_PRE(p != nullptr && p->ready)` — direct expression, no catalog cite. Use it only for an invariant that no catalog predicate names. Use (2) when you can, because an audit can then count the integer-overflow checks with `grep decide::no_overflow_sum`.

**Dual-side discipline:** each migration to these macros does an audit of both `CRUCIBLE_PRE` and `CRUCIBLE_POST`. Skip post only with documented rationale: tautological (body IS the post), racy (atomic CAS re-read opens TOCTOU), or structurally-not-guaranteed (XOR-collision corner case). See `feedback_pre_post_dual_discipline.md` for the pattern. Three classes of post recur: state-mutation (`state == new_value` after a setter), result-shape (returned value satisfies a structural invariant), lifecycle reset (ctor/init/clear/destroy returns the structure to a documented invariant).

**Two known traps:**
- **Disjunction-vs-implies for null-guarded post:** `decide::implies(p != nullptr, p->status == X)` evaluates BOTH args eagerly under C++ function-call semantics — `p->status` derefs null when p is null. Use C++ short-circuit `||` (`p == nullptr || p->status == X`) when the consequent dereferences a witnessed non-null pointer. See `feedback_decide_implies_eager_eval.md` (UBSan-caught regression on `Tx::activate`, fixed in `9a0fc58`).
- **Consteval-bypass on `this->` member predicates (GCC 16.1.1):** vanilla P2900 `pre()` / `post (r:...)` referencing class members through `this->` silently bypasses at consteval for foldable bodies. This is one reason for the contract rule above. The shim macros use `__builtin_trap()` (non-constexpr) to poison the surrounding consteval call.

Full per-axiom enforcement story for `CRUCIBLE_PRE` / `CRUCIBLE_POST` lives in `include/foundation/contracts/Pre.h` and `include/foundation/contracts/Post.h` docstrings.

### Abort path

```cpp
// src/foundation/SharedPermission.cpp
void shared_permission_pool_outlived_abort_() noexcept {
    core::report(core::Sink::Err,
                 "crucible: fatal contract violation: a SharedPermissionPool ended while shares were out.  ...\n");
    os::abort_process();             // SIGABRT, a core dump when the limit permits one
}
```

Some abort sites of the base have a helper of their own with this shape. The header declares the helper `[[noreturn]] CRUCIBLE_COLD`, and its body is in a source file. The Report family gives one fatal exit that each site can call: `foundation::core::fatal` in the base, and `fixy::fatal` in the other code (`include/foundation/core/Report.h`). `CRUCIBLE_COLD` expands to `[[gnu::cold, gnu::noinline]]`, so the helper lives in a cold section and does not pollute hot icache. The helper writes one diagnostic through the sink write of the Report family, and it calls the abort door `foundation::os::abort_process()` (§XXII "The doors (R4, R5)").

### Logging and tracing on hot path — banned

No `fprintf` / `std::cout` / `std::printf` / `std::format` on hot path — format parsing ≥100 ns, output syscalls flush buffers, noise pollutes measurement. Hot path uses atomic counters and structured events pushed to an SPSC ring for bg drain; human-readable output only on bg thread post-capture.

Development-mode trace gated on `NDEBUG` — release binary contains zero trace calls:

```cpp
#ifndef NDEBUG
  #define CRUCIBLE_TRACE(fmt, ...) \
      fprintf(stderr, "[%s:%d] " fmt "\n", __FILE__, __LINE__, ##__VA_ARGS__)
#else
  #define CRUCIBLE_TRACE(fmt, ...) ((void)0)
#endif
```

---

## XIII. Testing Discipline

Tests prove axioms hold. A failing test is an axiom violation, not a style issue.

### The load-bearing suite

These tests ARE the design guarantee. If they red, the guarantee is broken — stop and investigate.

| Test | Axiom(s) | Cadence |
|---|---|---|
| `bit_exact_replay_invariant` — `test_bit_exact_replay_invariant`, label `determinism` | DetSafe | Every PR |
| `cross_vendor_step_invariant` — not buildable until two compute backends exist; no compute backend exists at this time, and the CPU oracle is planned too | DetSafe | Release gate (multi-backend) |
| `fleet_reshard_replay` — not buildable until a fleet exists | DetSafe + BorrowSafe | Release gate |
| `bit_exact_recovery_invariant` — planned. No test reloads a stored region into a Vigil and compares a replay. `test_cipher` stores and loads one region, and it compares the content hash and the op count | DetSafe + MemSafe | Release gate |
| `checkpoint_format_stability` — `test_serialize` and `test_serialize_release_gate`, label `determinism`; no `TrainingCheckpoint` type exists, so the DAG wire format is the checkpoint format | DetSafe + LeakSafe | Every PR |
| SPSC rings under ThreadSanitizer — the `tsan` preset runs the full suite. The ring and channel tests that start threads are `test_trace_ring`, `test_trace_ring_pop_batch`, `test_meta_log`, `test_concurrent_rings` and `test_concurrent_channels` | ThreadSafe + BorrowSafe | Every PR (tsan preset) |
| Arena lifetime under ASan — the `default` preset puts ASan on every target of the Debug build. The arena tests are `test_core_bump_arena`, and in a build with AddressSanitizer `test_core_bump_arena_poison` and `test_core_bump_arena_poison_new_block` | MemSafe + LeakSafe | Every PR (default preset) |
| Numeric checks under UBSan — the `default` preset puts UBSan on each test executable and on each static library. The `ubsan-strict` preset puts the full UBSan set on every target, with signed overflow undefined. The numeric tests are `test_core_scalar_arith`, `test_saturate`, `test_saturated`, `test_checked` and, with `CRUCIBLE_FUZZ=ON`, `prop_checked_arith` and `prop_saturate_math_invariants` | TypeSafe + InitSafe | Every PR (default and ubsan-strict presets) |
| Repeat until failure — the `stress` test preset runs the `default` suite with `repeat until-fail:50`. No CI job runs it. `loop nightly` runs each test of a program of the build again through the evidence runner of repetition, to the target of the class `stress-passes` (`utils/assay/loop/evidence/targets.py`, `utils/assay/loop/entry.py`) | ThreadSafe (race detector) | Each run of `loop nightly` and `loop release` |

If `bit_exact_replay_invariant` reddens — STOP. Hidden state was introduced. Never merge.

### Per-axiom test coverage

Each new struct / function adds at least one test that exercises its axiom claims:

```cpp
// Axiom InitSafe: default-constructed state is fully specified
TEST(Axiom_InitSafe, TensorSlot_DefaultIsWellDefined) {
    TensorSlot s{};
    ASSERT_EQ(s.offset_bytes, 0u);
    ASSERT_TRUE(s.slot_id.is_none());
    ASSERT_EQ(s.dtype, ScalarType::Undefined);

    // Each padding byte is a member (§XV "Compile time", rule 7), and the
    // NSDMI of pad makes each byte of it zero.
    crucible::test::expect_no_padding_byte<^^TensorSlot>();
    for (std::uint8_t const byte : s.pad)
        ASSERT_EQ(byte, 0u);
}

// Axiom TypeSafe: strong IDs reject silent swap
TEST(Axiom_TypeSafe, OpIndexSlotIdNotInterchangeable) {
    static_assert(!std::is_convertible_v<OpIndex, SlotId>);
    static_assert(!std::is_convertible_v<SlotId, OpIndex>);
}
```

### Unit test discipline

1. **One test, one claim.** Prefix with `Axiom_<Name>_<Case>` or `Behavior_<Feature>_<Case>`.
2. **Deterministic.** Fixed seed `42`. No `std::rand`, no `system_clock`, no reading `/proc` or network. Reproducibility is load-bearing.
3. **Isolated.** Each test builds its own arena / rings / ops. No shared state between tests.
4. **Fast.** < 100 ms per test (except stress/replay). ~100 tests × 100 ms = 10 s CI — keeps iteration tight.
5. **No retries.** A flaking test = race condition or bug. Fix it. Never `--repeat until-pass`.
6. **Every contract has a test that violates it.** The tree has no `EXPECT_DEATH`. Do the violation in a child process (`fork`), and make sure that `waitpid` shows that the child ended on `SIGABRT`.
7. **A death test writes no core dump.** On the build host, `kernel.core_pattern` sends each core dump to systemd-coredump, and the kernel then ignores a core limit of 0. Each dump costs approximately 0.2 s in the test and leaves a core that only root can remove. `loop test-step` (`utils/assay/loop/teststep.py`) gives each executable test and each script test a soft core limit of 1 byte, and each child of the test gets it. At that limit, the kernel writes no core dump, and a debugger can still attach. To get the core of a crash, set `CRUCIBLE_TEST_CORES=keep`, and the test keeps the core limit of your environment.

### Sanitizer preset matrix

```bash
# ASan on every target, UBSan on the tests and the static libraries (the analyzer preset is separate): MemSafe, NullSafe, TypeSafe, InitSafe
cmake --preset default && cmake --build --preset default && ctest --preset default

# TSan: ThreadSafe, BorrowSafe
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan

# Stress (repeat-until-fail ×50): ThreadSafe race detection
ctest --preset stress

# Release: perf-bound tests, catches release-only codegen bugs
cmake --preset release && cmake --build --preset release && ctest --preset release

# Verify: contract enforcement + internal small-SMT (deferred)
cmake --preset verify && cmake --build --preset verify && ctest --preset verify
```

Pre-merge gate: `default` + `tsan` + `release`. Release gate: all four + `verify`.

### Property-based + fuzz

For structural invariants (Merkle hash stability, arena aliasing, IR normal form), property tests with Philox-seeded inputs:

```cpp
TEST(Property_ContentHash_StableUnderEdgePermutation) {
    for (uint64_t seed : {42ULL, 0xBADC0FFEE0DDF00DULL, 0xDEADBEEFCAFEBABEULL}) {
        Philox rng{seed};
        auto g  = generate_random_graph(rng, /*nodes=*/100);
        auto gp = permute_unordered_edges(g, rng);
        ASSERT_EQ(g.root_hash(), gp.root_hash())
            << "hash depends on edge order — DetSafe violation";
    }
}
```

Fuzzing via AFL++ / libFuzzer targets untrusted-input paths (Cipher deserialize, Merkle DAG load, recipe registry parse). Hot paths don't need fuzz — their inputs are already well-formed by construction.

### Benchmarks are not tests

`bench/` and `test/` are separate trees. Bench asserts measure **numerical results** on the dev hardware and gate against the previously-recorded baseline; binary-size and other structural-cap asserts (e.g. ≤ 500 KB binary) live in test. A test that accidentally measures latency is bad design — split it. Benchmarks can be noisy; tests cannot.

### Coverage targets

- Every public `.h` has a test.
- Every `CRUCIBLE_PRE` / `CRUCIBLE_POST` has a test that exercises both success AND violation.
- Every enum variant has a test (round-trip if serialized).
- Every error of a `fixy::Result` has a test that triggers it.
- Every `[[assume]]` has a test that proves the condition holds at every reachable call site.

No "% line coverage" number — coverage **of the 8 axioms** is the metric.

---

## XIV. Platform Assumptions

Hardcoded values. Changing any requires an audit sweep of the affected macros and `alignas`.

| Assumption | Value | Why |
|---|---|---|
| Cache line size | **64 bytes** | x86-64, most ARM. `alignas(64)` pervasive |
| Small page size | **4 KB** | x86-64 default. ARM may differ — use `sysconf(_SC_PAGESIZE)` at runtime for variable code |
| Huge page size | **2 MB** | x86-64 default huge page |
| Memory model | **TSO (x86) / weakly-ordered (ARM)** | Acquire/release correct on both |
| Endianness | **Little-endian** | x86 + ARM in practice; hashing assumes this |
| Word size | **64-bit** | No 32-bit support |
| Min x86 baseline | **AVX2 + FMA + BMI2** | Haswell-and-later |
| Optional x86 uplift | AVX-512, AMX | Opt-in per build via `-march=`; never assumed at the source level |
| Min ARM baseline | **ARMv8.2-A + NEON** | Graviton 2+. Apple cores have 128-byte cache lines, and the build refuses an Apple target (below) |
| Float representation | **IEEE 754** | `-fno-fast-math` enforces |
| Stack size | **8 MB** (Linux default) | Large arrays → arena, not stack |
| Canonical VA bits | **48** (x86-64 without LA57) | Pointer-tagging schemes assume this |
| Thread API | **pthreads** (the thread door of `fixy/os/ThreadTasks.h` in the base, `std::jthread` outside it) | Linux only |
| Syscall ABI | **Linux x86_64 / aarch64** | No Windows, no macOS in production |
| Kernel | **The release of `foundation::os::minimum_kernel()`** | A raw system call has no fallback of the C library. The function derives the release from each call of `foundation::os::Syscall` other than a feature call (`foundation/os/KernelFloor.h`), and the start-up check of `src/foundation/os/Syscall.cpp` refuses an older kernel with a message |

### Platform checks at build time

`include/foundation/Platform.h` holds the platform floor, and each translation unit of the tree includes that header. Each check stops the build on a target that this section excludes. Its message states the rule and the code to audit before the rule changes. The block that follows shows the checks, with the messages shortened:

```cpp
// Before the first include. On a target outside the floor, a system header can fail first.
#if !defined(__x86_64__) && !defined(__aarch64__)
#error "foundation supports x86_64 and aarch64 only. Before you add an architecture, audit ..."
#endif

#if defined(__APPLE__) && defined(__aarch64__)
#error "Apple aarch64 cores have 128-byte cache lines, and the tree assumes 64-byte lines. ..."
#endif

// After the includes.
static_assert(sizeof(void*) == 8, "foundation supports 64-bit targets only. ...");
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "foundation supports little-endian targets only. ...");
static_assert(__GCC_CONSTRUCTIVE_SIZE == 64, "the tree assumes 64-byte cache lines, and GCC gives a longer line ...");
#if defined(__x86_64__)
static_assert(__GCC_DESTRUCTIVE_SIZE == 64, "the tree separates two shared atomics by 64 bytes, ...");
#endif
```

The two cache-line checks read the interference sizes that GCC gives the target. For each x86 target, GCC sets the two sizes to 64. For an aarch64 core whose GCC tuning gives an L1 line, GCC sets the two sizes to that line. For each other aarch64 target, GCC sets the constructive size to 64 and the destructive size to 256, which names no line. For that reason, the destructive check applies only on x86_64. The checks read the macros, because `-Winterference-size` refuses a use of `std::hardware_destructive_interference_size` in a header.

No macro identifies an Apple core under Linux, and GCC gives no longer line for an Apple core. A Linux build for an Apple core passes the floor, although its cache lines have 128 bytes.

Four negative-compile fixtures in `test/foundation/neg/` show that the checks fire. `neg_platform_unsupported_architecture` and `neg_platform_apple_aarch64` set the architecture macros with `-U` and `-D`. `neg_platform_destructive_interference_size` and `neg_platform_longer_cache_line` set the interference sizes with `--param`. The test gives these flags to the compiler through `CRUCIBLE_NEG_EXTRA_FLAGS` (`loop fixture`, `utils/assay/loop/fixture/store.py`). The compile database then holds a unit of the host, which each guard that preprocesses the database can read. No fixture makes the pointer-size check or the endian check fail, because the host compiler has no 32-bit multilib and no big-endian target.

The two counter reads in `include/fixy/os/Time.h` each keep an `#error` arm. The arm marks the code that must get a counter read for a new architecture.

### When the assumptions change

- **New architecture** (RISC-V, Power): audit every `alignas(64)`, `CRUCIBLE_SPIN_PAUSE`, every counter read in `fixy/os/Time.h`, every endian-sensitive `bit_cast`.
- **Apple Silicon target**: cache line is 128 B. All `alignas(64)` becomes `alignas(CRUCIBLE_CACHE_LINE)` where the macro resolves per platform.
- **ARM 16 KB pages** (Apple, some Android): audit huge-page / `mmap` / `MADV_HUGEPAGE` code.
- **32-bit or 128-bit target**: not supported. Reject.

### Determinism across platforms

Under `BITEXACT_STRICT`, the same IR + same seed produces byte-identical output on any supported platform. This works because:

- IEEE 754 + `RN` rounding + `-fno-fast-math` = deterministic FP
- Philox4x32 is platform-independent (counter-based, bit-exact spec)
- Memory plan offsets are content-addressed (no alloc-order dependency)
- Canonical reduction topology (a UUID-sorted binary tree, planned: no reduction code exists at this time)
- `std::bit_cast` for serialization, with the limits of §IV — no endian-dependent `reinterpret_cast`

The CI test for this property, `cross_vendor_step_invariant`, is planned. It cannot be built until two compute backends exist (§XIII). When it exists, a new platform must pass this test before shipping.

---

## XV. Headers, Includes, and Modules

### Header discipline

1. **`#pragma once`** on every header. No include guards.
2. **Self-contained.** Every header compiles standalone. Add required includes directly; never rely on transitive pull-in. The sentinels of `test/layer/CMakeLists.txt` compile each header of `include/` alone. The builds of the presets `default`, `bench-fuzz` and `release-v3` compile each sentinel. The builds of `release`, `tsan` and `ubsan-strict` compile only the sentinel of each header with a preprocessor conditional, and `loop nightly` builds the target `layer_rest` with the others. A crucible header that cannot compile alone has a row in `test/layer/crucible-not-standalone.txt` with its reason. The rule `header-standalone` (the test `guard_header_standalone`) fails when a listed header compiles alone, so the list can only become shorter.
3. **IWYU** (include-what-you-use). If a `.cpp` uses `std::span`, include `<span>` — not via some project header that happens to pull it.
4. **No circular includes.** Refactor: one side gets a forward declaration, full include in the `.cpp` only.
5. **Forward declare in headers whenever possible.** Full definitions only when needed (inline methods, templates, `sizeof`).
6. **No precompiled headers.** PCH hides dependency bugs and complicates CMake. If build is slow, audit headers.

### Compile time

Each translation unit that includes a header compiles that header again, and each negative fixture compiles its headers again on each cold run. These rules keep that cost low. "The budgets of the tree" below gives each budget of the tree in one table: what it measures, its limit, the check that holds it, and where the check runs.

1. **A header does not check itself in each includer.** A header holds no self-test namespace and no `static_assert` at namespace scope, and it invokes no macro that writes one there. It holds no `static_assert` in the body of a function that is not a template, because the compiler evaluates that check in each includer too. The check file of the header holds them: `test/layer/checks/<layer>/<path>.cpp` for `include/<layer>/<path>.h`. Its first line of code includes its own header, and it keeps each check unchanged, in the same enclosing namespaces. `test/layer/CMakeLists.txt` compiles the check file in each build, in place of the sentinel of the header. A walk in a check file can read a namespace that another header adds to, so `test/layer/CMakeLists.txt` compiles some check files a second time, in the walk units of `test/layer/walks_across_headers.cpp`, after each header that can add to such a namespace. `test/layer/walk-checks.txt` lists these check files: each check file whose checks can call `members_of` on the reflection of a namespace that a header opens. `loop derive walk-units --write` (`utils/assay/loop/derive/walk_units.py`) writes the list from the parse tree, and the rule `derived-files` (the test `guard_derived_files`) fails when the list and the tree disagree. A `static_assert` inside a class or a template stays in the header, because it applies to each instantiation. The rule `header-checks` (`utils/assay/guard/engines/tsast/header_checks.py`, the test `guard_header_checks`) enforces the rule. `utils/ledgers/header-checks.txt` holds the checks that have not moved, one row for each key with its count and its reason. A row gives no output, and the counts can only decrease. A check whose result depends on the translation unit that includes the header stays, with a row and its reason.
2. **Compile-time tables are lazy.** A reflection walk, a roster or a table that not every includer reads is a variable template, or it is inside a template. Then only a translation unit that reads it evaluates it. The initializer of such a variable template must depend on the template parameter, as `make_gf_tables<Field>()` in `include/crucible/cntp/Fec.h` does. GCC 16 evaluates a consteval initializer that does not depend on the parameter where the template is declared, and no operation limit reports that cost. A non-template inline function that reads the table also makes each includer evaluate the table. A call inside the template that does not name the parameter can have the same effect: the call `make_nibble_tables(coeff)` in the AVX2 arm of `Fec.h` made each includer evaluate the table. So `Fec.h` names the parameter in each such call. The rule `header-checks` reads the parse tree and finds each reflection walk outside a template, because the operation count of GCC does not see it. A reflection query is a call of a `std::meta` or `std::define_static_*` function, a call that takes a `^^X` reflection, or a splice in a loop. The rule reports a query in the initializer of a constexpr, constinit or const variable or static data member, and in the type of an alias. In a function body, it reports a query in a constexpr local, and each expansion statement. A plain call, a cheap constant and a `^^X` alone are no finding. The rule also reports two kinds of a call. For a call of `std::define_static_array` or `std::define_static_string` outside a template, GCC instantiates the function in each includer. A call in a template has the same cost when no argument has a type that depends on a template parameter. `anchored_t` of `foundation/reflect/Anchor.h` gives an argument that type. GCC also evaluates a call with constant arguments in the body of a consteval function that is not a template, in each includer. A walk or a call in the ledger gives no output, and a new walk or call is an error. For a plain call, the compiler is the check: each header also compiles alone in a one-line unit at the operation limit of the rule `header-constexpr-ops`. `all` compiles the units of the headers that have no check file, and the target `layer_alone`, which the default leg and the release leg of CI build, compiles the others. The release leg compiles the SIMD arms that `-march=native` selects. A row of `test/layer/header-constexpr-ops.txt` gives one header a higher limit with its reason, and the rule `header-constexpr-ops` (the test `guard_header_constexpr_ops`) refuses a row that its header no longer needs.
3. **No heavy inline body in a header.** Each includer analyzes a non-template inline function again. A body that is cold or large goes to a source file.
4. **Builtins before headers.** A base header does not include an intrinsics header, `<thread>` or `<chrono>` for one function. Use the builtin, for example `__builtin_ia32_pause`, `__builtin_ia32_rdtsc`, `__atomic_load_n` or `__builtin_memcpy`. The rule `heavy-include` of the quarantine plugin (the test `guard_plugin`) rejects a new include of a heavy header outside the source root in a file under `include/`. A header is heavy when the user instructions of a unit that includes only that header are more than those of `<meta>` alone times the factor of the rule `heavy-include`. The heavy and light rows of `utils/rule-table.txt` give the instructions of each header, and `python3 utils/bin/loop derive header-costs --measure BUILD_DIR` measures them again with the hardware counter of `utils/assay/core/meter.py`. An include of a header with no such row is an error: measure the header. The rules `step-cost` and `instruction-total` measure the compile cost that a header adds to each unit. The SIMD arms of `crucible/SwissTable.h` and `crucible/cntp/Fec.h` call GCC builtins, and no header includes an x86 intrinsics header. Only an aarch64 arm includes `<arm_neon.h>`, and only a build for aarch64 compiles that arm. `utils/ledgers/heavy-include.txt` holds one set of rows, and the parse configuration `aarch64-debug-asan-syntax` gives its rows of `<arm_neon.h>` (§XXII "The ratchet").
5. **No giant translation unit and no giant function.** A generator writes its output as shards. Split a test file that compiles for more than 60 s at `-j1` by subject. Split a function that is large enough to make the debug-information passes explode. The build launcher (§V) writes the CPU time and the peak memory of each compile and each link, and the user instruction count of each compile, beside the output, and the rules of the table judge these records and the objects. The record of a ccache hit keeps the cost of the compile that made its object, from the cost store (§V). The rules `step-cost` and `instruction-total` read it. The guard check of `step-memory` does not judge a hit, and the build launcher judges only the memory of a hit (§V). The CPU time rises with the load of the host, and the instruction count of `utils/assay/core/meter.py` does not. For that reason, no rule judges the CPU time of a compile, and the kind `compile` of the rule `step-cost` judges its cost.
6. **No unity build and no precompiled header.** The reflection walks of this tree read each header that a translation unit includes, so a unity build or a precompiled header can change a result. A product test program with several files can compile them as one unit. Then no file of it writes a walk over a namespace or over a set of headers, and each file also parses alone. The parse builds check the second condition: each file is a unit of its own there (`crucible_test` of `test/CMakeLists.txt`). No check finds such a walk, so the first condition is a rule for the reader. Rule 5 applies to the one unit too. The rule `no-unity-pch` (`utils/assay/guard/engines/buildsys/build_config.py`, the test `guard_no_unity_pch`) rejects each unity build of CMake and each precompiled header, in the compile database and the replies of the CMake file API of the build, and in the presets of the tree.
7. **No padding bit in the element of a large fixed list.** With `-ftrivial-auto-var-init=zero`, GCC writes one store for each padding hole of each element of a fixed list in an automatic object, with no loop. Make each padding byte a member, as `include/crucible/cog/CogIdentity.h` does with `pad`, and call `expect_no_padding_byte` of `test/padding_bytes.h` in a test of the type. The rule `padded-list` of the quarantine plugin (`utils/tools/quarantine/declaration.cpp`, the test `guard_plugin`) rejects a new fixed list of more elements than its row of `utils/registry.txt` permits, when its element type has a padding bit. It reads the type of each alias, variable and data member, and each return type and parameter by value, in the files of `include/` and `src/`, when the unit completes the type. A base file counts only in its sentinel unit. `utils/ledgers/padded-list.txt` holds the padded lists that the tree has today, and a row gives no output.
8. **A second configure compiles nothing.** A configure run writes a generated file or a link only when its content or its target changes. The compiler launcher gives ccache the source tree as `base_dir`, so a cache hit records no dependency path of another build directory. The rule `reconfigure-noop` (`guard check --rule reconfigure-noop --build-dir BUILD`), a step of the CI build job, of `loop gauge` and of the gate of `loop land`, configures a build again and requires that the two builds after it compile nothing and that each dependency in the log of Ninja exists. A ctest test cannot configure the build that runs it, so the test `guard_reconfigure_noop_witness` runs the rule only on its planted projects.
9. **A cold fixture compile is fast.** A fixture compiles cold on its first run and after each change of a file that it reads. `loop fixture` (`utils/assay/loop/fixture/store.py`) measures the user and system CPU time and the user instructions of each such compile, and the store entry keeps the measures. The kind `fixture` of the rule `step-cost` judges the instruction count. No rule judges the CPU time, because it rises with the load of the host, and a compile with no count has no cost judge. After each run, the driver writes `NAME.inputs` with the cost and the files of the compile, for the rules `instruction-total` and `quarantine`. The record also holds the census of the quarantine plugin (§XXII "The ratchet"). The compile keeps the plugin, so the key of a stored result holds the bytes of the plugin, and a new build of the plugin compiles each fixture again. The parts of `fixture_store_self_test` test each verdict of the rule and the record.
10. **A constant evaluation is small.** Each translation unit and each negative fixture compiles with `-fconstexpr-ops-limit` at `CRUCIBLE_CONSTEXPR_OPS_LIMIT` of the root `CMakeLists.txt`, the GCC default of 33,554,432 operations. The session oracle reads the same line (`utils/assay/oracle/probe.py`). A translation unit that needs more takes a source-file `COMPILE_OPTIONS` property with its reason, beside the flag in `CMakeLists.txt`. Compile-time code in a loop does not change a `std::vector` in each step. In a constant evaluation of this GCC 16 build, one `push_back` with one `pop_back` costs about 455,000 instructions, a read through `operator[]` about 37,000, and a read through a pointer about 10,500. Use a pool that only grows, or a fixed array, and read it through a pointer. Commit 6f70a05fe did this in the bounded asynchronous subtype search, and the slowest subtype shard fell from 88 G to 36 G instructions with the same answers.
11. **A test is fast and small.** `cmake/TestLauncher.cmake` puts `loop test-step` (`utils/assay/loop/teststep.py`) in front of each test. `CMAKE_TEST_LAUNCHER` puts it in front of each test whose command is an executable target, and `crucible_script_test()` puts it in front of each script test. A negative fixture has no launcher, and `loop fixture` judges its own run with the same function. The launcher runs the test in a clean environment. It keeps only the variables that `canonical_environment()` of `utils/assay/loop/teststep.py` keeps, and it sets the locale `C.UTF-8` and the time zone `UTC`. The rule `registry` refuses a property of a test that gives the test a variable that the launcher drops. The launcher measures the wall time and the peak memory of the test, and it writes the record `BUILD_DIR/test-records/NAME.test.cost`. It also counts the user instructions of the test and of each process that the test starts, with the hardware counter of `utils/assay/core/meter.py`, and the record keeps the count. The kind `test` of the rules `step-memory` and `step-cost` judges the run, unless the program of the test is in the directory `bench` of the build. Behind the emulator of a cross build, the count holds the instructions of the emulator, so `step-cost` does not judge it, and the record keeps no count (the emulator of `utils/assay/loop/teststep.py`). A test that passed fails above the limit of a rule, unless a ledger row keeps it, up to the kept value of the row. The record keeps the wall time as a plain fact, and no rule judges it, because it increases when the host is short of memory. The count does not. A host with no accurate counter gives no count, and the run then has no judge of its instructions. A test that waits for a different thread in a loop runs more instructions when the host is in use. On 2026-10-12, with two tests for each CPU, such counts increased up to 21 times, to at most 12.1 G, less than the limit of the kind `test` of `step-cost`. The rule `registry` (the test `guard_registry`) refuses a test that the launcher and the fixture driver do not run. A ledger row of a test that the build does not register gives no finding, and a write keeps it.
12. **Each test preset has a timeout.** Each test preset of `CMakePresets.json` sets a timeout for each test, as the hard stop. Never raise a timeout to make a slow test pass.
13. **A hard stop only warns on a GitHub runner.** With `GITHUB_ACTIONS=true`, `utils/assay/core/meter.py` sets no CPU limit, and `loop step` gives a warning for a step past its hard stop, because the hard stops apply to the build host. No measured rule judges a time.
14. **The inner loop.** Use the `default` preset and its build directory `build`. The command `cmake --build build` builds the tree. `DEFAULT_JOBS` of `utils/assay/core/proc.py` is the CPU count of the process. At each configure, `cmake/JobPools.cmake` gives that count to the Ninja pool of the compiles through `loop jobs`, and half of it to the pool of the links. A build then runs at most that count of compiles at one time, also with a larger `-j`. The host gives each job count, and no file of the tree gives a literal count. A build preset gives no jobs, and a test preset gives `"jobs": ""`, one test for each processor of the host. The rule `build-graph` refuses an edge that is not in its pool. Each link runs mold with the thread count of the rule `build-graph` (§V), and that rule holds each link edge of `build.ninja` to its count. The command `python3 utils/bin/loop test build -j N` builds the tree too. With no jobserver in `MAKEFLAGS`, it takes a lease of the slot pool of the host with a slice of N slots, 32 at most, and its build and its tests obey the jobserver of the lease. The lease grows past its slice only while no other lease waits (the pool of `utils/assay/loop/heavy.py`). `python3 utils/bin/loop heavy -j 32 -- COMMAND` runs a command such as `cmake --build build` (with no `-j`) in such a lease. Then it runs each negative fixture. It also runs each executable test, each script test and each test of the master guard with an input that changed after its last pass. The inputs of an executable test and of a script test include the files of its read set, which the test launcher traces. A script test with no usable read set runs on each call. The plants, the ledger, the registry row, the rule table, the scope and the import closure of a rule are inputs of the tests of the rule (`utils/assay/loop/inputs.py`). The files that the search of the module of the rule reads are inputs too. The HEAD commit is an input only of a test that can call a function of `READS_HISTORY` of `utils/assay/core/git.py`. The list of the files, each `.gitignore` and each `.gitattributes` are inputs only of a test that can call a function of `READS_NAMES`. The clean environment of the test launcher (rule 11) is an input of each test behind the launcher, and a different variable of the shell is not. The result of each run with the status 0 also goes into the store `test-results` in the root of the caches (`utils/assay/core/cache.py`), which each build directory and each work tree share. The shared key of a test holds no path of the source root or of the build directory. A test with no such result in its own build directory is skipped when the store holds a result for its shared key, unless its last run in its own build directory had a different status. A test of a rule that reads a build runs on each call. After its build, `loop test` parses each configured parse build (§XXII "The ratchet"). It prints the number of tests that it skipped and the reason, and it reports no skipped test as passed. After each call, it appends one line to `build/loop-history/history.jsonl`. The line holds the wall time and the CPU time of the build and the tests, the host load, and the critical path of the build. `python3 utils/bin/loop history build` prints the history as a table. The test `affected_tests_self_test` holds `loop test` to its rules. `python3 utils/bin/loop land -m SUBJECT --patch FILE --` (`utils/assay/loop/land.py`) lands a change on main by compare-and-swap. A patch that does not apply as text composes by a three-way merge of each file, and a ledger merges by its rows (the merge of `utils/assay/loop/land.py`). When the two sides change the mint inventory, the gate writes it from the build of the composed tree before the tests (the built files of `utils/assay/loop/gate.py`). Each other conflict refuses the request and names the file. Before the swap, its gate (`utils/assay/loop/gate.py`) gives the commit to the warm tree of a free lane in the work root, and it runs `loop test --all` in each configuration that the change selects. Up to the size of the slot pool divided by 32 landings run at the same time, each in a lane of its own, and the lane that loses the swap composes again on the new main (the lanes of `utils/assay/loop/land.py`). Each configuration takes a lease of its own from the slot pool. In each other configuration of objects, it runs each test that the change can change there. A test that is red alone too rejects the commit. The gate has no base side, so main must stay green.
15. **ccache reads the dependency file.** The launcher of ccache in `cmake/Ccache.cmake` sets `depend_mode=true`, so ccache takes the inputs of a unit from its dependency file. The quarantine plugin adds its own inputs to that file: the fact file of each file that the unit reads, and the mode stamp of each file with a finding (`utils/assay/loop/stamps.py`). A change of a home row, a witness row or a file path of a layer row then compiles only the units that can use the row. A change of each other row that the plugin reads compiles each unit. The build writes the fact files of the changed source files before its first compile. The result store of the negative fixtures keys on the bytes of each file, so each fixture that includes the header compiles again.
16. **The totals stay small.** Each budget of one job can pass while the sum of all jobs increases, for example through one more include in a base header. On 192 cores the wall time of a build or a test run is at least its total CPU time divided by 192. The rule `instruction-total` (`utils/assay/guard/engines/buildsys/cost_totals.py`) adds the user instructions of the compile of each object of the target `all` and of each negative fixture. It compares the sum with the two baseline rows of `utils/ledgers/instruction-total.txt`, and the error of a growth names the largest compiles. A configuration is the build kind and the options of §XXII "The ratchet". The rule judges only a build of the configuration `x86_64-debug-asan`, the build of the inner loop and of the gauge of rule 17. It does not apply to a build of a different configuration, and its ledger holds no configuration row. To accept a growth, raise the baseline in the same commit with `python3 utils/bin/guard write --rule instruction-total --build-dir build --reason TEXT`. A sum below its baseline passes, because a ledger fails only on a growth, and `guard write` lowers the baseline. The record of a ccache hit keeps the count of the compile that made its object (§V). A build with a hit for each compile then has the sum of a cold build. A unit with no count is an error, unless no unit has a count and a compile ran with no count, on a host with no counter. This rule fails when the cost of templates or of constant evaluation increases, also when no include changes. `guard warnings` (`utils/assay/guard/warnings.py`) adds the CPU time of the fixtures, the executable tests and the links, and it counts the links. The rule `instruction-total` holds the cost of the compiles of the objects. `guard warnings` prints each of these totals as a plain number with its unit. No rule judges them, because a CPU time changes with the load of the host.
17. **The edit-loop gauge.** Run `python3 utils/bin/loop gauge` before each stage gate, because it takes minutes and no test runs it. It clones the tree at its HEAD commit, makes the build directory of the clone warm, and writes nothing into the work tree. The clone is in the work root of `utils/assay/core/cache.py`, `~/.cache/crucible-work`, which is not in a checkout. Its warm build runs with no ccache, so each compile record holds its instruction count, and the test `guard_instruction_total` runs in the clone. Each run puts a statement with a new number into `breakpoint()` of `include/foundation/Platform.h`, builds the tree and runs each test. The gauge compares the median of the instruction counts of the builds with the rule `edit-build-instructions`. It prints each other measure as a plain number with its unit. Examples are the wall times and the CPU times of the steps, the instruction counts of the tests, and the peak memory. `--keep` keeps the clone, and `--reuse DIR` measures more runs in it.
18. **No cell gets worse.** A cell is one named piece of work of a program of cells. The program `bench_alloc_cells` holds the cells of the allocator. `python3 utils/bin/loop cells BUILD_DIR` runs each cell three times, and it writes the record `alloc-cells.json` of the build. The rules `alloc-memory` and `alloc-work` (`utils/assay/guard/engines/buildsys/cell_budgets.py`) compare that record with one row for each value. The rule `door-work` does the same for the cells of the parallel loops and the channels, from the program `bench_door_cells` and the record `door-cells.json`. The option `--suite door` measures them. They judge only a build of the configuration `x86_64-release-v3`. A write adds the row of a new value and lowers the row of a better one. Only the owner raises or removes a row, and the call names each such row. The reason of the row then holds the date and the words of the owner, and a removed row stays in the ledger with them. `loop land` compares each ledger with the one of the base commit. It refuses a row that is gone, and a raise or a removal with no new words of the owner. It shows each other raise and removal in a line that starts with `RAISED BY THE OWNER`. The rows of the memory are exact. A change of a large reservation can move the addresses of a cell, and the cell can then take one page more with no defect. The rule shows this page, and the owner decides. The file `utils/known-gaps.txt` lists each case where a measurement found another program better than this one, and `loop gaps` prints it. A gap leaves the list only when our measured value is level with the best one. `loop land` refuses a weaker list with no new words of the owner.

### The budgets of the tree

A measured rule of `utils/registry.txt` holds the limit of each budget with a row: the field `limit` and its unit. A rule can have one limit for each kind of item, such as `limit=compile:4,link:1,test:1.5`, and the judge of an item reads the limit of its kind. A value above the limit gives an error, which fails the test or the step. A value at or below the limit gives no output. Change a limit only with a measurement, and give the numbers in the commit. A measured rule does not judge an object, a link or a test of the directory `bench` of the build (the scope of `utils/assay/core/budget.py`). Only the rule `build-graph` judges each link edge, also an edge of `bench`, because it holds the flags of a link and not a cost.

A row of the ledger of a measured rule of the policy max, `utils/ledgers/<rule>.txt`, keeps an item above the limit with a reason, and a kept item gives no output. The row holds the measured value of the item at its write, and it keeps the item only up to that value with the noise of its unit: 100 % for a time, 10 % for a memory, 5 % for an instruction count, 4 % for the machine code of an object, 5 % for the bytes of a header alone, and none for a byte count of static TLS (the noise of `utils/assay/core/budget.py`). A later rise above that value gives the error of an item with no row again, so a row cannot hide a drift. The KIND cell of a row is the kind of its item, and it is empty for a rule with one limit. A row has no build kind, and it judges its item in each build. `python3 utils/bin/guard write --rule RULE --build-dir DIR --reason TEXT` writes a row for each item above the limit that no row keeps, or a higher kept value. The write needs the reason, and it lowers no row of an object or a step. After a cut, `python3 utils/bin/loop land --series BRANCH --lower RULE ITEM --lower-reason TEXT --` lets the gate lower the named row to the largest measure of its configurations (the lower of `utils/assay/guard/engines/buildsys/cost_budgets.py`).

Three rules with a limit have a ledger of a different policy. The rule `instruction-total` compares a total with the baseline rows of its ledger, and a write with no reason lowers the baseline (rule 16). The rules `heavy-include` and `padded-list` count findings in their ledgers. A row gives no output, with a reason or with none.

The other rules of the table count findings or facts, and no rule gives a warning. A measure that fails nothing is a plain number. A check writes such numbers to `<build>/check-warnings`, because ctest shows no output of a test that passes. `python3 utils/bin/guard warnings BUILD_DIR` prints them after the totals of the build, and the CI step "Check warnings" runs it after the tests. Each test of the table has the label `ci_guard`, so it runs in each local test run and in the step "Test" of the CI build job.

| Budget | What it measures | Limit | Held by | Runs in |
|---|---|---|---|---|
| `step-cost` | The user instructions of one step: the compiler run of a compile job, a cold fixture compile, and a test with each process that it starts | 140 G for a compile, 75 G for a fixture and 750 G for a test | The test `guard_step_cost`, the test launcher and the fixture driver | Test run |
| `step-memory` | The peak memory of one step: a compile job, a link, and a test with each process that it starts | 3.5 GB for a compile, 7 GB for a compile of the preset `analyzer`, 1 GB for a link and 1.5 GB for a test. So four compiles, or two of the analyzer, fit into the 16 GB of a CI runner. The build launcher fails a compile or a link above its limit | The build launcher, the test launcher, the fixture driver and the test `guard_step_memory` | Build, test run |
| `object-size` | The machine code of one object: its largest function, and the sum of its executable sections | 320 KB for a function and 1024 KB for an object | The test `guard_object_size` | Test run |
| `heavy-include` | The user instructions of a unit that includes only a header outside the source root, for each such header that a file under `include/` includes, as a multiple of those of `<meta>` | More than 1.25 | The test `guard_plugin` | Test run |
| `header-checks` | The self-test namespaces and the namespace-scope checks of a header (rule 1) and its reflection walks (rule 2) | A new one | The test `guard_header_checks` | Test run |
| `header-constexpr-ops` | The operations of one constant evaluation in a header that compiles alone | 1,000,000 | The limit flag of the one-line units of `test/layer`, and the test `guard_header_constexpr_ops` | Build (`layer_alone` in the default leg and the release leg of CI) |
| `padded-list` | The elements of a fixed list whose element type has a padding bit | More than 63 | The test `guard_plugin` | Test run |
| `no-unity-pch` | A unity build of CMake or a precompiled header in the tree | Each one | The test `guard_no_unity_pch` | Test run |
| `build-graph` | The pool of each compile, custom compile, link and archive of `build.ninja`, and an order-only input of a compile that a link writes (rule 14). Also the depfile and the headers of a custom object, and the last `--threads` that a link edge gives mold (§V) | 4 threads. Each edge outside its pool, each wait and each custom object with no depfile or header is an error. Also a link edge whose last `-fuse-ld` is not mold, with no `-B` directory that holds `ld.mold`, or with no `--no-fork` | The test `guard_build_graph` | Test run |
| `reconfigure-noop` | The compiles after a second configure | One compile | `guard check --rule reconfigure-noop`, and its planted projects in the test `guard_reconfigure_noop_witness` | The gate of `loop land`, CI build job, test run, before each stage gate (`loop gauge`) |
| Test timeout | The wall time of one test | The timeout of the test preset stops the test | ctest | Test run |
| `quarantine` | The distinct findings of the quarantine plugin in each directory and kind, from the sections of the objects of `all` and from the census in the record of the run of each negative fixture (§XXII "The ratchet") | A count above its ledger row, a finding in a directory that the ledger does not hold, a row of a probe with no reason, a fixture with no current census in a build with a fixture run, and a file of the tree that only the compiles of fixtures read | The test `guard_plugin` | Test run, after the fixtures, CI build job |
| `artifact-symbols` | The imports of each static library of the root, with the provider of each import, in one set of rows for each build (§XXII "The doors (R4, R5)"), and the references of each library outside the base to each throw helper of libstdc++ (§XII) | An import with no row, with no provider or with no record that explains it, and a count of a throw helper above its row | The test `guard_artifact_symbols` | Test run |
| `artifacts` | The needed libraries, the run path directories and the archive members from outside the build of each executable, shared library and module of `all`, for each group, in one set of rows for each build (§XXII "The doors (R4, R5)"). Also the hardening properties of each such artifact: PIE, RELRO, immediate binding, a stack that the processor cannot execute and the control-flow protection (§V) | A fact with no row. Also, which no row admits: a run path directory that the host does not give, and each missing property | The test `guard_artifacts` | Test run |
| `static-tls` | The bytes of the base thread-local variables of one member of a static library of the root, and the bytes of the TLS block that one shared library or module of `all` puts into the static TLS (§XXII "Static TLS (R19)") | 256 bytes | The test `guard_static_tls` | Test run |
| `instruction-total` | The user instructions of the compiles that made the objects of `all`, also for a ccache hit, and of the fixtures, against the baseline, in a build of the configuration `x86_64-debug-asan` | A growth over 5 % | The test `guard_instruction_total` | Test run, after the fixtures |
| `edit-build-instructions` | The user instructions of the build after one code edit of a base header, the median of the runs | 11,800 G | `loop gauge` (rule 17) | Before each stage gate |
| `alloc-memory` | The peak of the memory and of the address space of each cell of the allocator, the memory that stays 0, 1, 5 and 10 s after its work, the bytes of one purge step, and its mappings (rule 18) | The row of the value | The test `guard_alloc_memory` | Test run |
| `alloc-work` | The page faults, the system calls and the user instructions of each cell of the allocator, the calls of one purge step, and the chunks that threads claim beside it (rule 18) | The row of the value, with 4 more page faults, or with 0.2 % and one more instruction | The test `guard_alloc_work` | Test run |
| `door-work` | The user instructions of one shard of a parallel loop and of one call of a channel, and the instructions in the code of a large caller (rule 18) | The row of the value, with 0.2 % and less than one instruction for a shard and a call | The test `guard_door_work` | Test run |

### Include order convention

```cpp
// In a .cpp file:
#include <crucible/ThisUnit.h>        // 1. own header first (catches missing includes)

#include <crucible/OtherUnits.h>      // 2. project, alphabetical

#include <third_party/lib.h>          // 3. third-party (rare in Crucible)

#include <cstdint>                    // 4. C stdlib
#include <atomic>                     // 5. C++ stdlib
```

### Hot path is header-only

- **Hot path** (`TraceRing`, the bump of `BumpArena`, `Expr`, `MerkleDag`, `CKernel`, `PoolAllocator`): header-only. Enables cross-TU inlining even without LTO.
- **Cold path** (Cipher cold tier, serialization, CLI, tools): `.h` + `.cpp` split. Reduces rebuild cost when implementation changes.
- **Templates**: always header-only (mandatory).
- **`inline` functions**: header-only with `inline` keyword (ODR).

### Namespace discipline

- All code is in one of three root namespaces, or in a namespace nested in one of them. `foundation` holds `include/foundation/` (`foundation::permissions`), `fixy` holds `include/fixy/` (`fixy::session`), and `crucible` holds the runtime (`crucible::mimic::nv`, `crucible::forge::phase_d`).
- **No** `using namespace std;` at file or namespace scope, ever. Inside function body OK when the benefit is clear.
- Anonymous namespaces for TU-local helpers. Not the `static` keyword (deprecated for this purpose).
- Don't use `using X::foo;` to leak implementation details from a nested namespace to a parent.

### C++20 Modules and precompiled headers — not used

The tree uses `#include` only. A measurement on 2026-10-01 tried a precompiled header for each include prefix of the negative fixtures, and C++20 header units with include translation for the whole tree. Both changed results, so neither landed:

- GCC 16 drops the native `pre` and `post` specifiers of a function template and of a member of a class template when it writes a header unit or a precompiled header. This is one reason for the rule that the tree uses `CRUCIBLE_PRE` and `CRUCIBLE_POST` only. Each build holds the rule (§XII "The contract rule").
- A header unit does not see what its includer declares before the include, so an eager seal check in a header stops working. `source_location_of` can also name a different file.
- GCC 16 has many module defects: internal compiler errors, a module file that GCC cannot read again in C++26 mode, a lost `= delete("reason")` text, and template instances that do not merge.

Header units cut the CPU time of the fixtures by about 4.5 times, so try them again with GCC 17. Check the reflection results and the contract results first.

### One-definition rule (ODR) discipline

- `inline` on every function in a header (including single-line getters).
- `inline` on every `constexpr` variable in a header.
- Template specializations: inline + in a header.
- Anonymous namespace for TU-local: never in a header.

---

## XVI. Safety Wrappers

These library types make the axioms from §II true at compile time. They are in `include/fixy/` and in `include/foundation/permissions/`. Most wrappers add no cost at run time: `sizeof(Wrapper<T>) == sizeof(T)`, and under `-O3` the machine code is that of the bare primitive. A wrapper whose lattice stores its grade per instance, such as `fixy::RecipeSpec<T>`, adds the size of that grade.

### Header catalog

| Header | Axioms it enforces | Role |
|---|---|---|
| `fixy/Qtt.h` | MemSafe, LeakSafe, BorrowSafe | Move-only `Linear<T>`. `.consume() &&` takes ownership; `.peek() const&` borrows. Construction is `[[nodiscard]]`. `Linear<T>` has the linear marker of `foundation/Linear.h`. Its move assignment is user-provided, so it is not trivially copyable. |
| `fixy/Refined.h` | InitSafe, NullSafe, TypeSafe | `Refined<Pred, T>`. The mint `mint_refined` checks the predicate with a precondition that obeys the contract semantic. Downstream bodies trust the invariant. |
| `fixy/Secret.h` | DetSafe + information-flow discipline | Classified-by-default `Secret<T>`. Escapes only via `declassify<Policy>()` with a grep-able `secret_policy::*` tag. |
| `fixy/Tagged.h` | TypeSafe | Phantom tags in `fixy::tags` for provenance (`source::FromUser`, `source::FromDb`, `source::FromInternal`) and trust (`trust::Verified`, `trust::Unverified`). Mismatch at call sites = compile error. |
| `fixy/session/Handle.h` | BorrowSafe | `SessionHandle<Proto, Resource>`: type-state protocol channels. Each `.send()` / `.recv()` returns a new type carrying the remaining protocol. Wrong order or missing step = compile error. State lives in the type; zero runtime cost. |
| `foundation/core/Arithmetic.h` | TypeSafe, DetSafe | `checked_add` / `wrapping_add` / `saturating_add` and the other operations of the three sets, over `__builtin_*_overflow`. The trapping form of an operation is its checked form and `expect`. `foundation/core/Checked.h` holds the compile-time capacity gates `safe_*`. |
| `fixy/Mutation.h` | MemSafe, DetSafe | `AppendOnly<T>` — no erase/resize. `Monotonic<T, Cmp>` — advance-only with contract guard on the step. |
| `foundation/core/ConstantTime.h` | DetSafe (side-channel resistance) | `ct::select`, `ct::eq`, branch-free primitives for crypto paths and Cipher key handling. |
| `foundation/permissions/Permission.h` | BorrowSafe, ThreadSafe, MemSafe | `Permission<Tag>` — phantom-typed move-only token (sizeof = 1, EBO-collapsible) encoding CSL frame rule. The tag tree, the rows of the tags and the split manifests. `ReadView<Tag>` in `ReadView.h` for lifetime-bound borrows. Factories: `mint_permission_root`, `mint_permission_split`, `mint_permission_combine`, `mint_permission_split_n` and `mint_permission_combine_n`. |
| `foundation/permissions/SharedPermission.h` | BorrowSafe, ThreadSafe, MemSafe | `SharedPermission<Tag>` + `SharedPermissionPool` for fractional read sharing (atomic refcount + mode upgrade), the guard of one share, `with_shared_read` and `mint_permission_share`. |
| `foundation/permissions/FederationDoor.h` | BorrowSafe | The tag of a federation peer and `federation_admission_key`, the key of the one constructor of its token, which only the admission of `fixy/Federation.h` makes. |
| `foundation/permissions/PermissionFork.h` | ThreadSafe, BorrowSafe | The `WriteView` that a fork lends a body, and its one door `with_write_view`, which lends a token to a body and gives the token back. `mint_permission_fork_inline<Children...>(ctx, parent, callables...)` is the CSL parallel composition rule with the bodies inline in child order. Its constraint `CtxFitsPermissionForkInline<Ctx, Parent, Children...>` asks for `SplitsInto<Parent, Children...>`. Foundation starts no thread. |
| `fixy/concurrent/PermissionFork.h` | ThreadSafe, BorrowSafe | `mint_permission_fork<Children...>(ctx, parent, callables...)` is the same rule as a fork-join with one thread for each child, which the thread door of `fixy/os/ThreadTasks.h` starts and joins. Its constraint is `CtxFitsPermissionFork<Ctx, Parent, Children...>`, the inline fit and a context that has `Effect::Bg`. Each mint gives back the parent permission after all bodies complete. |

Every header is self-contained. Two cold bodies are in the library `foundation`, so
that an includer does not compile them: the two aborts of `SharedPermission.h` in
`src/foundation/SharedPermission.cpp`, and the formatter of the Report family. Three
cold bodies are in the library `fixy`: the sysfs probe of
`fixy/os/Topology.h` in `src/fixy/os/Topology.cpp`, the door of
`fixy/os/ThreadTasks.h` in `src/fixy/os/ThreadTasks.cpp`, and the hooks and the
reports of the session watch of `fixy/session/Watch.h` in
`src/fixy/session/Watch.cpp`. The thread door starts and joins the threads of
the fork of `fixy/concurrent/PermissionFork.h`, the stage threads of
`fixy/concurrent/Pipeline.h` and the workers of `fixy/concurrent/Spawn.h`, so the
tree has one copy of that body. Its raw calls stand in
`src/fixy/os/RawThread.cpp`, the one owner of `<pthread.h>`. The doors of `foundation/os` and `fixy/os` also
have source files of their own (§XXII "The doors (R4, R5)"). A program that
includes `fixy/session/Handle.h` links `libfixy.a`.
The other headers are header-only. The dependency rule is the layer
rule, and the rule `layer-boundary` of the quarantine plugin and the rule
`layer-residual` of the parse tree enforce it: `foundation` names only
`foundation` and `std`, `fixy` names `foundation`, `fixy` and `std`, `crucible`
names anything below it.

**There is no line cap**, because a line count cannot tell a table from a
god-header. A split follows the concerns of a header, and each closed rule set
stays in one header, so that no answer depends on which headers a file includes.
The diagnostic catalog has two concerns. `foundation/diag/Tag.h` holds the
vocabulary of a tag, and the domain files of `foundation/diag/tags/` hold the
prose of the tags. `foundation/diag/Catalog.h` includes each domain file and
derives the closed set of the tags. A header that names a category or one tag
includes `Tag.h` or the domain file of the tag. The permission tokens have
three concerns. `foundation/permissions/Permission.h` holds the token, the tag
tree, the rows and the split and combine mints.
`foundation/permissions/SharedPermission.h` holds the share, the guard and the
pool, and `foundation/permissions/FederationDoor.h` holds the key of a
federation peer token. The check file of `Permission.h` holds the fixture tags
of the checks, so no includer reads them.

For scale, `fixy/Collision.h` and `fixy/Predicates.h` each have more than 1,000
lines, and `wc -l` gives the count of today. The headers of `include/foundation/`
and `include/fixy/` are 29% comment, so their size is code and not prose. Header
size is a review question about concerns, not a gate.

### Usage rules

1. **Public API params wrap raw primitives.** `fn(Refined<positive, int> n)` — never `fn(int n)`. Bodies then trust the invariant without re-validating.
2. **Every resource type wraps in `Linear<T>`** — file handles, mmap regions, TraceRing, channel endpoints, arena-owned objects with drop semantics.
3. **Every load-bearing predicate gets a named alias** — `PositiveInt`, `NonNullTraceEntry`, `ValidSlotId`, `NonEmptyView<T>`. Not anonymous refinements at call sites.
4. **Every classified value wraps in `Secret<T>`** — Philox keys, Cipher encryption keys, private weights, credentials. Declassification requires a `secret_policy::*` tag.
5. **Every trust-boundary crossing uses `Tagged<T, source::*>`** — deserialized input, network payload, FFI return. An API that takes only sanitized input asks for `source::FromInternal`.
6. **Every fixed-order protocol uses `SessionHandle<...>`** — handshakes, init sequences, channel lifecycles, plan-chain acquisition.
7. **Every append-only or monotonic structure wraps** in `AppendOnly<>` / `Monotonic<T, Cmp>` — event logs, generation counters, version numbers, Cipher warm writes.
8. **Every crypto path uses `ct::*` primitives** for comparisons and selections. Non-CT code in a `with Crypto` context is a review reject.
9. **Every concurrent producer/consumer endpoint wraps in `Permission<Tag>`** — handles holding a Permission are `Pinned`; cross-thread handoff goes through `mint_permission_fork` (structured concurrency), `SharedPermissionPool::lend()` (refcounted shared read), or move-into-`std::jthread`-lambda (single owner). Never a raw `std::thread` without a Permission token; never two threads simultaneously calling the same `try_push` on a shared queue without a Permission split. The cache-tier rule (§IX) decides whether to actually parallelize — Permissions just prove the access pattern is sound.

### Compiler enforcement

- `-Werror=conversion` + the wrapper types together prevent accidental unwrapping across boundaries.
- `Linear<>`'s deleted copy constructor refuses a second copy of a linear value at compile time. GCC 16 has no `-Wuse-after-move` (it rejects `-Werror=use-after-move` as an unknown option), so the language does not see a second `std::move` of one local. The rule `use-after-move` (`utils/assay/guard/engines/tsast/use_after_move.py`, the test `guard_use_after_move`) is the enforcement: it refuses any use of a local after `std::move`, on any path, across the tree. It catches `Permission<Tag>` double-use after split/fork. The list `PROBE_FILES` of the module holds the tests that read a moved-from object on purpose, each with its probe, and the rule does not read them. The rule has no ledger. The controls `control-known-miss-*` of `utils/plants/use-after-move/` hold what it cannot see: a use through a pointer or through a reference that a call gives, a move inside a callee that takes `T&`, and a `try_` call that moves its argument when it does not succeed. The rule refuses a fifth known miss. A lambda in a local that captures a name by reference reads that name at each call that can run it, because the grammar gives a simple capture the node `lambda_capture` with the field `reference`.
- `[[nodiscard]]` on every wrapper type's constructor forces the caller to capture the return value.
- Contracts on `Refined<>` and `Monotonic<>` constructors fire at construction sites under `semantic=enforce` (Debug) and `semantic=observe` (Release, through a handler that aborts). Under `semantic=ignore` (CRUCIBLE_CONTRACT_IGNORE_OPTIONS) they compile to `[[assume]]` hints, optimizing downstream code as if the invariant always holds.
- A deleted copy constructor on `Linear<>`, `Secret<>`, `SessionHandle<>` and `Permission<Tag>` makes the compiler refuse an accidental copy. The move constructor of `Linear<>` and of `Permission<Tag>` is trivial, and their move assignment is user-provided, so neither class is trivially copyable.
- `mint_permission_split`, `mint_permission_combine`, `mint_permission_split_n` and `mint_permission_combine_n` read the concept `SplitsInto<Parent, Children...>` in their bodies, and a refused split names its cause in a `static_assert`. `mint_permission_fork` has `SplitsInto` in its constraint `CtxFitsPermissionFork`. A split into subregions that no tag states is a compile error. The shards of a region, `Slice<Parent, I, Count, SplitName>`, are a split only as the full set 0 to Count - 1 of one split.
- A contract violation ends the process: the handler in `src/foundation/ContractHandler.cpp` calls the abort door `foundation::os::abort_process()`, which sends `SIGABRT` to the calling thread through the signal door and ends the process with `exit_group` after a trap. A violation never causes undefined behavior (P1494R5).

### Review enforcement

Rules for code review and grep-guards:

- `declassify<` without a `secret_policy::*` policy tag → reject.
- `const_cast` → reject (banned per §III).
- `reinterpret_cast` → reject. Use `std::bit_cast` with the limits of §IV.
- `std::chrono::system_clock` → reject (use `steady_clock` or `rdtsc`).
- A new public API taking raw `int`, `size_t`, `void*`, or `T*` without a wrapper → questioned on review; almost always rewritten.
- A new resource-carrying type without `Linear<>` → questioned; must have justification.
- Any `[[unlikely]]` body of more than 8 non-trivial lines without being outlined into a `CRUCIBLE_COLD` helper → reject.
- A new concurrent producer/consumer pair without a `Permission<Tag>` discipline → questioned; bare `std::thread` + raw atomic SPSC is an old-style pattern; new code uses `Permission<Tag>` for the static safety + `mint_permission_fork` for handoff.
- A `mint_permission_root<X>()` call site outside `main()` / a Vessel/Keeper init function → reject; root-mint is once-per-program-per-tag and review-discoverable via `grep mint_permission_root<` exactly because of this rule.
- A tag states its split in its own members: the parent names its children with `using permission_split = split_into<Children...>;`, and each child names its parent with `using permission_parent = Parent;`. No unit states a split for a tag of a different file. A tag that is a class template states it in the template, and a specialization of that template outside its file → refused by the rule specialization-home.
- A `Permission<Tag>` stored in a struct field of a type that is itself shared between threads (i.e., not Pinned + not handle-pattern) → reject; defeats linearity.
- Bypassing `ParallelismRule` (through `mint_parallel_for` or `mint_spawn`) to spawn N raw threads when working set is L2-resident → questioned; cache-tier rule (§IX) says sequential wins. Override requires bench evidence and a justification comment.

### How a graded wrapper is built

A grade is a claim about the value, so each door that attaches a grade to a value takes a key. `foundation::algebra::grade_key<Authority>` in `include/foundation/algebra/Graded.h` is that passkey. Its constructors are private and `Authority` is its one friend, so only a member of `Authority` can build a key. Three doors of `Graded` take the key: the two-argument constructor, `inject` of a relative monad, and the keyed `peek_mut`. A search for `grade_key<` therefore lists every site that attaches a grade.

Some doors take no key. If the grade of a lattice says nothing about the bytes, the lattice opens `peek_mut`, the default constructor and `at_bottom()` with no key. Where the grade is the value, or `grade_of` calculates it from the value, the constructor from the value alone takes no key.

A band is an alias over `Graded<Absolute, L::At<Tier>, T>` in `include/fixy/Bands.h`, for example `fixy::DetSafe<Tier, T>` or `fixy::NumericalTier<Tolerance, T>`. The one door of a band is `fixy::mint_band<Band>(value)`. `Band` must name the band exactly, and the authority of the key is a class local to the mint. A search for `mint_band<` therefore lists every site that sets a tier. `fixy::relax<WeakerTier>(band)` moves a band down its lattice and never up.

`fixy::RecipeSpec<T>` is not a band. It stores the tolerance tier and the reduction family at run time, and its one door is `fixy::mint_recipe_spec(value, tier, family)`.

### Canonical wrapper-nesting order

Composition is **wrapper-nesting**, not one large product lattice. Each `Graded<Modality, Lattice, T>` instantiation is one algebraic slice, and a stack of wrappers puts several axes together, outer to inner. The order is canonical, because nesting is order-sensitive: `Stale<Tagged<T>>` and `Tagged<Stale<T>>` are two different types. The row hash folds along the stack, so a stack in a different order compiles but gets a different cache slot. `include/fixy/CanonicalOrder.h` states the order. A site that must have that order uses the concept `fixy::canonical_order::CanonicallyOrdered<Stack>` as a constraint. Review asks why a stack has a different order, unless a comment gives the reason for the separate cache slot.

```
DetSafe ⊃ NumericalTier ⊃ Vendor ⊃ ResidencyHeat ⊃
  CipherTier ⊃ AllocClass ⊃ Wait ⊃ Stale ⊃ Tagged ⊃ Refined ⊃
  Secret ⊃ Linear ⊃ Computation
```

The tier of the hot path is no layer of the stack. `hot_path_tier_v` of `include/fixy/Bands.h` reads it from the row of the `Computation`: a subrow of `Row<Nondet>` is Hot, a row that holds Alloc and is a subrow of `Row<Alloc, Nondet>` is Warm, and each other row is Cold.

Outer wrappers carry "higher-level" properties (where in the system this runs, what tier it serves); inner wrappers are "closer to the value" (provenance tags, refinement predicates, classification, ownership). Reading example bottom-up: the value `T` is wrapped in `Computation<Row, T>` to declare its OS-effect row, then in `Linear<>` to declare exclusive ownership, then in `Secret<>` to mark as classified, and so on outward. Reading top-down: `DetSafe<Pure, ...>` says "a deterministic source produced the bytes", and the rest of the stack refines what kind of value it is.

Worked example — a tensor that comes back from a Bg-context kernel, BITEXACT, NV vendor:

```cpp
fixy::DetSafe<fixy::DetSafeTier_v::Pure,
    fixy::NumericalTier<fixy::Tolerance::BITEXACT,
        fixy::Vendor<fixy::VendorBackend_v::NV,
            foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>,
                                             ResultTensor>>>>
```

Each band has a one-element grade, and the carrier `Computation<R, T>` adds no storage to `T`. The four-deep nest therefore has the size of `ResultTensor`.

**F\*-style named aliases** in `include/fixy/Aliases.h` give names to the common compositions. `Pure<T>` is `DetSafe<DetSafeTier_v::Pure, Computation<PureRow, T>>`, and `Tot<E_os, T>` is `DetSafe<DetSafeTier_v::Pure, Computation<E_os, T>>`. Use the aliases at production call sites, because the full stack is long for everyday code.

**Order-discipline summary:**

1. Wrapper authors construct stacks in canonical order. Deviations question on review unless commented with a deliberate cache-slot-separation rationale.
2. The fold mixes the salt, the modality and the lattice identity of each layer with the contribution of the layer inside it. The combiner is order-sensitive, so `W<X>` and `X` fold to different hashes, and `W1<W2<T>>` and `W2<W1<T>>` fold to different hashes too.
3. `Computation<R, T>` is the innermost member of every effect stack. It is the carrier, and each other layer is metadata about it. Its specialization in `foundation/effects/Effect.h` folds the row `R` first and the payload `T` second.
4. **Append-only extension of the effect enum.** A new effect atom (for example `Effect::Refute`) takes the next free position, and no existing position changes. Cache invalidation then touches only the entries that contain the new atom. `Row<Effect::Bg>` keeps its hash, because the underlying value of `Effect::Bg` does not change.

`Permission<Tag>` is not itself a `Graded` wrapper and does not enter the
wrapper-nesting stack. `permission_row_t<Tag>` connects effectful ownership to
Met(X) rows instead (§IX). A tag whose row is `Row<>` can mint without a context.
A row-bearing tag needs ctx-bound mints, transfers, splits, shares and pool
borrows, and the `Ctx::row_type` of that context must admit the tag row.

**How the row hash folds.** `include/foundation/diag/RowHash.h` holds one fold for every graded wrapper, so no wrapper has a specialization of its own. The fold reads the shape that a wrapper publishes: `modality`, `lattice_type` and `value_type`. It mixes a salt and the modality with the canonical identity of the lattice. Then it mixes the result with the contribution of the payload, which recurses into the next layer. A wrapper that also publishes `row_discipline`, such as a sealed refinement, folds that identity between the lattice and the payload. A bare type contributes zero.

Other carriers have folds of their own. `RowHash.h` names no effect, so `include/foundation/effects/Effect.h` holds the specialization of the effect row, `Computation<R, T>`, a capability context, `Ctx` and `Capability`. Each header that declares an effect carrier includes `Effect.h`, so the fold of a carrier is in each unit that can name the carrier. A carrier that publishes `row_discipline` and `row_payload` goes to the discipline fold. A session handle publishes the Stepping modality and goes to the stepping fold. The multi-axis binding in `fixy/Fn.h` has its own specialization.

The lattice identity is a reflected name, so the graded fold is not portable across toolchains. So the row hash stays inside one process. Peers use `federation_key_with_toolchain<T>()` of `include/fixy/FederatedNumbers.h` for their keys: the toolchain tag, then the numbered id of the federated form of `T`, which reads declared numbers and no name. `test/fixy/row_hash_census.h`, which `test/fixy/test_row_hash_wrappers.cpp` includes, reads the carrier roster by reflection. It gives an error for each wrapper that folds to zero with no stated reason. `test/foundation/test_row_hash.cpp` holds the algebra of the fold. `utils/tools/dump_row_hashes.cpp` with its committed golden `utils/tools/row_hash_golden.txt` is the cross-build witness. `python3 utils/bin/loop derive row-hashes --write` writes the golden from the output of that program in a build. The rule `derived-files` (the test `guard_derived_files`) fails when the golden and the output of an x86_64 build are not the same bytes.

### GCC 16 contracts — implementation gotchas

Real-world issues encountered implementing the wrappers.  Document them here so the next person doesn't rediscover them.

**The tree has no `pre` or `post` specifier.**  Each build rejects one (§XII "The contract rule").  So the rules of the specifier syntax do not apply here: the place of a specifier after `noexcept`, and the `const` that a value parameter needs when a postcondition reads it.  `CRUCIBLE_POST` is a statement of the body, and its condition can read each parameter.

**`-fcontracts` and `-freflection` require `-std=c++26`.**  CMake's compiler-probe step runs before the project's `CMAKE_CXX_STANDARD` takes effect, so putting these flags in `CMAKE_CXX_FLAGS` via the preset breaks configuration.  The root `CMakeLists.txt` sets them at target level instead, with `target_compile_options(crucible_dialect INTERFACE -freflection -fcontracts)` after `project()` declares the standard.

**`handle_contract_violation` must be defined by the program.**  GCC 16 / libstdc++ 16 does not ship a default handler.  Every program that enables contracts must provide one; otherwise the link fails with `undefined reference to handle_contract_violation(std::contracts::contract_violation const&)`.  The project default is `src/foundation/ContractHandler.cpp`, a weak definition that ends in the abort door `foundation::os::abort_process()`.  The example shows the smallest handler of a program outside the tree.

```cpp
#include <contracts>
void handle_contract_violation(const std::contracts::contract_violation& v) {
    fprintf(stderr, "contract: %s\n", v.comment());
    std::abort();
}
```

### GCC 16 reflection — implementation gotchas

**Reflection APIs return `std::vector<std::meta::info>`.**  Since `std::vector` uses `operator new`, you cannot assign the result directly to a non-`static` `constexpr` local and then iterate it with `template for` — the `operator new` allocation is not constant in the expansion-statement's required-constant-expression context.

```cpp
// ✗ WRONG — non-static constexpr local crossing consteval→runtime
constexpr auto members = std::meta::nonstatic_data_members_of(^^T, ctx);
template for (constexpr auto m : members) { ... }  // ERROR

// ✓ CORRECT — static gives the local a constant address
static constexpr auto members = std::define_static_array(
    std::meta::nonstatic_data_members_of(^^T, ctx));
template for (constexpr auto m : members) { ... }
```

`std::define_static_array` (P3491R3) materializes the vector into a static constexpr array, bypassing the allocator boundary.

**`access_context::current()` is mandatory.**  Reflection introspection primitives take an `access_context` as their second argument (P3293R3 plumbing).  `std::meta::nonstatic_data_members_of(^^T)` compiles, but returns fewer members than expected; always pass `std::meta::access_context::current()`.

**Unstructured bindings in `template for`.**  An expansion statement iterating a pack where each element needs destructuring must use a `constexpr auto` binding, not `auto&`.  `&` reference bindings create a non-constant expression.

### GCC 16 toolchain — build gotchas

**Clangd parses with stale config after a toolchain swap.**  After dropping Clang from the presets, IDE diagnostics may still show `Unknown argument: '-freflection'` and `'__config_site' file not found` errors.  Delete `build/compile_commands.json` and reconfigure: `rm -rf build && cmake --preset default` so clangd re-reads the new compile flags.  The actual build is unaffected.

**Runtime libstdc++ resolution.**  Binaries compiled with the local GCC 16 tree link against that tree's `libstdc++.so.6` which is newer than the system's.  Without an rpath, they fail at runtime.  On each configure, `cmake/Toolchain-gcc16.cmake` calculates the rpath `<prefix>/usr/lib64` from the GCC prefix (`cmake/ToolchainRunPath.cmake`). The root `CMakeLists.txt` gives it to each link with `add_link_options()`, so an edit of the rpath reaches each build directory with a plain configure. To make sure of the rpath, use `readelf -d build/test/test_X | grep RUNPATH`.

### What the wrappers do not cover

- **Flow-sensitive refinement propagation.** GCC does not prove a `Refined<>` invariant holds across multiple function boundaries. The wrapper checks at construction; the body inside the function trusts the invariant. Chaining requires either re-wrapping at each boundary or an SMT-discharged proof via the `verify` preset (§I).
- **Alias analysis.** `Linear<>` catches double-consume on a single value but not two pointers to the same underlying object created through unsafe channels. Review + `-fsanitize=address` + the axioms from §II are the line of defense.
- **Compile-time information flow.** Branching on a `Secret<>` value is not rejected at compile time. `ct::*` primitives and the constant-time discipline (§III opt-out of `memory_order::consume`, crypto paths using `ct::select`) are opt-in.

For those properties, the `verify` preset reserves space for an internal small-SMT solver (deferred — interim: contract enforcement only); see §I. No external solver dependency.

---

## XVII. Identifier and Readability Discipline

Code tells a story. Reading a function should read like prose — a noun subject, a verb action, an adjective condition. Every identifier reads as a sentence fragment that narrates what the thing IS or DOES. The primary reader of this codebase is an agentic LLM — so names carry semantic weight equal to types. With no RTTI and no throw in the artifact, an identifier's spelling is often the only remaining signal an automated tool has about semantics; ambiguous names degrade grep, code review, and future refactoring equally.

### Names by part-of-speech

Pick the word class intentionally:

- **Nouns** for data, state, fields, values: `arena`, `pool`, `recipe`, `resolvedBackend`, `pendingRegion`, `completedLength`. Plural for collections: `slots`, `edges`, `operands`, `pendingObligations`.
- **Verbs** for actions — functions, methods, effectful steps: `buildTrace`, `interpretRegion`, `classifyKernel`, `publishKernel`, `emitDiagnostic`. Lead with a verb. Factory helpers: `makeRegion`, `makeLoop`, not `regionFromSpec`.
- **Adjectives / past participles** for transformed values: `alignedSize`, `sortedArgs`, `pinnedSlots`, `deadNodes`, `canonicalHash`, `validatedEntry`. Describes what happened.
- **Question verbs** (`is`, `has`, `should`, `must`, `can`, `will`, `was`, `needs`) for booleans and predicates — see telling-word rule below.

### Telling-word rule for predicates and booleans

Every `bool`, every `[[nodiscard]] bool` query, every `*_flag` name, every `is_*`/`has_*` axiom discipline MUST start with or contain a question verb so a reader can mentally complete the sentence:

- `is_compiled`, `is_recording`, `is_flushing`, `is_valid`, `is_initialized`, `is_mutable` — "Is this <X>?"
- `has_scalar_args`, `has_pending_region`, `has_reflected_hash`, `has_tensors` — "Does this have <X>?"
- `should_retain_mode_on_divergence`, `should_suppress_recording` — "Should we <X>?"
- `must_terminate`, `must_be_contiguous`, `must_be_pinned` — "Must this <X>?"
- `can_fuse`, `can_coerce`, `can_elide_guard` — "Can we <X>?"
- `will_publish`, `will_block_on_wait` — "Will this <X>?"
- `was_consumed`, `was_declassified`, `was_validated` — "Was this <X>?"
- `needs_rehash`, `needs_reclassify`, `needs_flush` — "Does this need <X>?"

**Forbidden predicate shapes** (reject on review):

- `ok`, `valid` (standalone, without `is_`), `good`, `done`, `flag`, `check`, `b`, `p`, `pred`, `set` — these do not form a sentence; the reader cannot tell what is being asked. Rename: `ok → was_dispatched_without_divergence`; `valid → is_well_formed`; `done → has_reached_terminal_state`; `flag → a named is_*`.
- Negation via prefix `not_`: prefer the positively-named inverse (`is_consumed` over `is_not_consumed`; write `!is_consumed` at the call site). Double negatives (`not_unused`) are banned.

Test names (fuzzer property checks, gtest-style names) obey the same rule: `prop_hash_determinism` (property under test), `invariant_bit_exact_replay` (invariant being checked), `prop_kernel_cache_roundtrip` (behavior exercised). Never `test1`, `test_bug`, `my_test`.

### Hard rules

- **Banned**: any non-ASCII character in a C++ identifier (variable, parameter, function, template parameter, member, namespace). No Γ, no α, no ω, no μ, no ≤. Doc-comments MAY cite papers or specs with Unicode (`fmix64` from xxHash, the `Θ(log n)` complexity of Chase-Lev). Code MAY NOT.
- **Banned**: single-character identifiers (`g`, `t`, `e`, `s`, `x`, `b`, `n`, `r`) in any scope except numeric `for` loop induction over a range, and the capability parameter `a` (next section).
- **Banned**: two-character identifiers (`ty`, `ex`, `fn`, `st`, `pt`, `tc`, `ok`, `nf`). Abbreviations are not names.
- **Discouraged**: identifiers ≤ 3 characters. Prefer `scope` over `sc`, `param` over `p`, `binder` over `b`, `result` over `r`, `grade` over `g`, `index` over `i`.

### Allowed exceptions (canonical technical terminology)

Five categories of short names are exempt because they ARE the standard vocabulary in their domain — renaming them would make the code less recognizable, not more:

- **Crucible ontology primitives**: `Vigil`, `Keeper`, `Relay`, `Cipher`, `Canopy`, `Meridian`, `Observe`, `Warden`, `Vessel` are full words and fine at any length. Their short aliases in hot paths are not — use the full name.
- **Hot-path idiomatic short names** canonical in Crucible: `op` (an operation), `args` (the arguments of an operation), `ndim` (uint8_t), `dtype` (ScalarType), `a` (the `::foundation::effects::Alloc` capability parameter of every BumpArena/MerkleDag allocator function), `arena` (the `BumpArena&` beside it), `ctx` (an execution context: `foundation::effects::Ctx` in a ctx-bound mint, or `CrucibleContext`), `bg` (`::foundation::effects::Bg` context — the background-thread context that holds the Alloc, IO and Block atoms), `fg` (the foreground context. Its capability type is `foundation::effects::ctx_cap::Fg`, and it permits no effect atom, because hot-path code holds no capability), `ms` (MetaIndex strong ID), `ring` (TraceRing&). Established in TraceRing.h / MerkleDag.h; rename would be churn.
- **Binary-operation sides** (the FX/parser convention, preserved): `lhs` / `rhs` inside `add(lhs, rhs)`, `mul(lhs, rhs)`, `compare(lhs, rhs)`. Fine in accessors (`binop_lhs()`, `binop_rhs()`) because they project fields whose semantics are exactly "left side" / "right side".
- **Loop induction variables** over a compile-time small range: `i`, `j`, `d` (dimension), `k` inside `for (uint8_t d = 0; d < ndim; ++d)`. `d` for dimension is idiomatic because `ndim` is the canonical spelling of the upper bound.
- **Template type parameters** in generic code: `T`, `U`, `V`, `T1`, `T2` are canonical STL-style naming. A template parameter named `Predicate` is fine; one named `Fn` or `F` depends on role — a type-erased callable is `Callable` or `Predicate`, not `F`. Single-letter OK only for type-level `T`-style.

### Required patterns

- Every helper function name states what it does (`build_trace`, not `trace`; `classify_kernel`, not `classify`; `compute_storage_nbytes`, not `nbytes`). Exception: the hot-path idiomatic short names above.
- Pattern variables / structured bindings name their role: `auto [birth_op, death_op] = slot_lifetime(s)` — not `auto [b, d]`. Match arms / switch on `kind`: the bound variable names its semantic role (`matched_op` / `diverged_op`, not `mi` / `di`).
- Every intermediate `let`-binding (const local) is named after its role: `const uint32_t aligned_size = (n + ALIGNMENT - 1) & mask;` — not `const uint32_t n2`, not `tmp`. Crucible's `auto te = ops[i];` is fine because `te` in that file is consistently "TraceEntry reference" — established canonical.
- Fold / loop accumulators name the element type in plural or the semantic role: `uint64_t content_hash`, `uint32_t total_inputs`, `size_t num_edges` — not `acc`, `r`, `sum`.
- Boolean helpers follow the telling-word rule: `is_linear_grade`, not `linear_check`; `has_refinement_clause`, not `refinement?` (we're C++, no trailing `?`); `should_reject`, not `reject`.

### Lemma / theorem / invariant names

C++ test names and invariant names obey the same rule: compose a question: `isConsumed_impliesGradeZero`, `bitExact_ofReplay`, `wellFormed_ofChecked`. Never `lemma1`, `wf_thm`, `tc_test`. Test-suite names that describe the invariant should lead with the invariant name, not the test index.

### Apply unconditionally to new code. Apply opportunistically to existing code when refactoring — don't open rename-only PRs.

If an edit touches a function body, its local names become your problem; rename while you are there. Do not expand scope to other functions just to rename them. The delta between "good naming" and "perfect naming" is never worth a dedicated PR.

### Review checklist entry

Before committing, grep the diff for: single-letter identifiers outside loop ranges, two-letter abbreviations, `tmp`/`res`/`ret`/`buf`/`ptr` (unqualified), `ok`/`valid`/`done`/`flag`, `!not_*` double-negations, non-ASCII in identifiers. Every match is either a canonical exception (loop `d`, hot-path `op`/`args`/`nargs`) or a rename target.

---

## XVIII. Hard Stops (Review Checklist)

Every PR passes all hard stops or is rejected.

**HS1.** Fix root cause, never bump a timeout or workaround. Timeouts mask races.

**HS2.** Clean on `default`, `tsan`, and `release` presets before merge. All three are GCC 16 — no other compiler is supported (§I).

**HS3.** No unwanted files — no .md summaries, no helper/utils. New files only when structurally necessary.

**HS4.** No destructive git — no `checkout`/`reset`/`clean`/`stash` without explicit permission. No `--no-verify`. Atomic commits.

**HS5.** Measure, don't guess. Run 10+ iterations, worst observed is the bound. Variance > 5% = throttling = results invalid.

**HS6.** No `sed`/`awk`. Edit tool only. Every change visible in diff.

**HS7.** All 8 axioms checked on every struct, every function, every edit. Not just the axiom being worked on.

**HS8.** Zero `-Werror=` violations. Warnings-as-errors are the minimum bar.

**HS9.** No vendor libraries. No cuBLAS, no cuDNN, no NCCL, no libcuda. Kernel driver ioctls only (see MIMIC.md §36).

**HS10.** No allocation on hot path. Arena or preallocation. `new`/`delete` in hot code = rejected.

**HS11.** Determinism preserved. Same inputs → same outputs, bit-identical under BITEXACT recipe. The test `test_bit_exact_replay_invariant` must pass.

**HS12.** Permission discipline on every new concurrent endpoint. New producer-consumer pairs use `Permission<Tag>` (or `SharedPermission` + Pool for SWMR). New thread-spawn sites either use `mint_permission_fork` (structured) or document why a raw `std::jthread` move is appropriate. Bypassing the discipline is questioned on review.

**HS13.** No regression at the chosen parallelism factor. If `ParallelismRule` or any new threading code chooses parallel(N), `bench/bench_no_regression.cpp` must show ≤5% regression vs sequential at that workload's footprint tier. Cache-resident workloads stay sequential by default; DRAM-bound workloads parallelize.

**HS14.** Every new mint factory ships with at least 2 negative-compile fixtures. Per the Universal Mint Pattern (§XXI) discipline, a `mint_X(ctx, args...)` factory's `requires` clause is the single load-bearing soundness gate — and a soundness gate without a witness that it FIRES is just a comment. Each fixture demonstrates a distinct mismatch class (unfit ctx residency, non-bridgeable direction, malformed parameter, etc.). It lives in the negative-compile directory of its layer: `test/fixy/neg/` or `test/foundation/neg/` for `include/fixy/` and `include/foundation/`, a `test/*_neg/` directory for `include/crucible/`. The rule `mint` of the engine plugin (`utils/assay/guard/engines/plugin/mint.py`, the test `guard_plugin`) reads the mint records of the quarantine plugin, and it counts the fixtures of each mint in its own layer only. A mint with fewer than two fixtures is an error, unless a row of the kind `-` of `utils/ledgers/mint.txt` admits it with its reason. A row that admits no mint passes, and the write of the landing gate removes it.

---

## XIX. When to Update This Guide

Update rules here when:

1. A new UB class is discovered in production or CI → add to footgun catalog.
2. A new GCC/libstdc++ feature lands that measurably helps an axiom → add to opt-in.
3. A measurement invalidates a "perf wisdom" here → replace with the measured version.
4. A rule is consistently violated without consequence → investigate whether the rule is still necessary.
5. A new Permission tag tree, split statement of a tag, or PermissionedFoo primitive lands → add a row to §IX or §XVI cataloging it.
6. The cache-tier rule (§IX) is invalidated by a new microarchitecture → re-measure with `bench/bench_no_regression.cpp`, update the table.

Every change to this guide is a semi-major commit with rationale. This guide is the contract between engineer and codebase.

---

## XX. The Cost Hierarchy

When in doubt, the cost of failure ordering is:

```
Correctness  >  Determinism  >  Security  >  Latency  >  Throughput  >  Code size
```

Never trade correctness for latency. Never trade determinism for throughput. Security is non-negotiable (replay determinism IS a security property). Latency matters because of the per-op recording cost on the hot path — but only after the first three.

### Concurrency cost ordering

A separate ordering applies inside the concurrency layer (§IX). When deciding "should this be parallel?":

```
Sequential-correctness  >  No-regression-vs-sequential  >  Type-system safety (Permission)  >
    Cache-tier appropriateness (ParallelismRule)  >  NUMA locality  >  Maximum throughput
```

A parallel design that regresses small workloads is worse than no parallelism at all. A parallel design that races (no Permission discipline, raw threads, shared mutables) is worse than a sequential design that's slow. The cost-model heuristic is in service of the no-regression rule, not the maximum-throughput rule. **"Just right" beats "as much as possible"** — measured every time.

---

## XXI. The Universal Mint Pattern

**Every cross-tier composition factory in Crucible follows ONE shape:**

```cpp
template <ParametricArgs..., eff::IsCtx Ctx, RuntimeArgs...>
    requires CtxFitsX<X<...>, Ctx>
[[nodiscard]] constexpr auto mint_X(Ctx const&, RuntimeArgs...) noexcept -> X<...>;
```

The `mint_*` prefix is load-bearing. It marks every site where the type system verifies a CROSS-TIER FIT and synthesizes a fresh authoritative instance of `X`. After mint, the value is trusted; subsequent operations run at full speed with no further check.

### Two flavors of mint

The convention has TWO modes, distinguished by whether the mint threads ctx-driven policy:

- **Token mint** — synthesizes a fresh authoritative token whose authority derives from a parent token (or root authority). It has no `CtxFitsX` gate. A permission token mint takes an optional leading context, and a tag that declares a non-empty effect row makes that context necessary. Examples: `mint_permission_root<Tag>()`, `mint_permission_split<L,R>(parent)`, `mint_cap<E>(source)`. No session mint is a token mint: each session mint takes a context, and its gate admits the effect row of the protocol.
  - Note that `mint_permission_split` and `mint_permission_combine` consume a parent token and produce fresh children/parent — the children/parent are authoritative tokens that didn't exist before the call. Mint applies even though the operation is shape-preserving decomposition/composition.

- **Ctx-bound mint** — threads ctx-driven policy through the constructed type. Ctx is the FIRST parameter; the requires-clause is a single `CtxFitsX<X, Ctx>` concept. Examples: `mint_from_ctx<E>(ctx)`, `mint_session<Proto>(ctx, res)`, `mint_permissioned_session<Proto>(ctx, res, perms...)`, `mint_substrate_session<...>(ctx, handle)`, `mint_endpoint<...>(ctx, handle)`.

### The canonical mints (status legend: ✅ shipped • 🚧 planned • 🔮 future tier)

| Status | Layer | Mint | Concept gate | Returns |
|---|---|---|---|---|
| ✅ | Permission token | `mint_permission_root<Tag>([ctx])` | `PermissionRootArgs<Tag, Args...>` | `Permission<Tag, Brand>` with a fresh brand |
| ✅ | Permission token | `mint_permission_split<L, R>([ctx,] parent)` | `PermissionSplitArgs<L, R, Args...>`; the body asserts `SplitsInto<P, L, R>` | `pair<Permission<L, Brand>, Permission<R, Brand>>` |
| ✅ | Permission token | `mint_permission_combine<P>([ctx,] l, r)` | `PermissionCombineArgs<P, Args...>`; the body asserts `SplitsInto<P, L, R>` | `Permission<P, Brand>` |
| ✅ | Permission token | `mint_permission_split_n<Children...>([ctx,] parent)` | `PermissionSplitNArgs<tuple<Children...>, Args...>`; the body asserts `SplitsInto<P, Children...>` | `tuple<Permission<Children, Brand>...>` |
| ✅ | Permission token | `mint_permission_combine_n<P>([ctx,] children...)` | `PermissionCombineNArgs<P, Args...>`; the body asserts `SplitsInto<P, Children...>` | `Permission<P, Brand>` |
| ✅ | Permission token | `mint_permission_share([ctx,] perm)` | `PermissionShareArgs<Args...>`; an untracked share, with no pool | `SharedPermission<Tag, Brand>` |
| ✅ | Ctx-bound permission token | `mint_permission_fork<Children...>(ctx, parent, callables...)` | `CtxFitsPermissionFork<Ctx, P, Children...>` (the inline gate plus `CtxOwnsCapability<Ctx, Effect::Bg>`) | `Permission<P, Brand>` after the threads join |
| ✅ | Ctx-bound permission token | `mint_permission_fork_inline<Children...>(ctx, parent, callables...)` | `CtxFitsPermissionForkInline<Ctx, P, Children...>` (`IsCtx`, the context admits each tag, `SplitsInto`) | `Permission<P, Brand>` after the bodies run in child order |
| ✅ | Capability token | `mint_cap<E>(source)` | `CanMintCap<E, S>` | `Capability<E, S>` |
| ✅ | Ctx-bound | `mint_from_ctx<E>(ctx)` | `CtxOwnsCapability<Ctx, E>`: the row of the context contains `E` | `Capability<E, cap_type_of_t<Ctx>>` |
| ✅ | Grade token | `fixy::mint_band<Band>(value)` | `ExactBand<Band>`; the key authority is a class local to the mint | `Band` |
| ✅ | Grade token | `fixy::mint_recipe_spec(value, tier, family)` | `RecipeSpecPayload<T>` | `RecipeSpec<T>` |
| ✅ | Ctx-bound | `mint_session<Proto>(ctx, res)` | `CtxFitsSession<Ctx, Proto, Res>` | the first handle of `Proto`, with `EmptyPermSet` |
| ✅ | Ctx-bound | `mint_permissioned_session<Proto>(ctx, res, perms...)` | `CtxFitsPermissionedSession<Ctx, Proto, Res, Tags...>` (a non-empty tag set) | the first handle of `Proto`, with `PermSet<Tags...>` |
| ✅ | Ctx-bound | `mint_forked_channel<Proto, SelfTag, PeerTag>(ctx, parent, res_self, res_peer, self_body, peer_body)` | `CtxFitsForkedChannel<Ctx, Proto, Parent, SelfTag, PeerTag>`, plus checks of each resource and each body | `Permission<Parent, Brand>` after the two threads join |
| ✅ | Ctx-bound | `mint_substrate_session<Substr, Dir>(ctx, std::move(handle))` | `CtxFitsSubstrateSessionMint<Substr, Dir, Ctx>` (`IsBridgeableDirection` and `CtxFitsSession` of the default protocol) | the first handle of `default_proto_for_t<Substr, Dir>` |
| ✅ | Ctx-bound (Tier 2) | `mint_endpoint<Substr, Dir>(ctx, std::move(handle))` | `CtxFitsEndpointMint<Substr, Dir, Ctx>` (the substrate gate and a copyable context) | `Endpoint<Substr, Dir, Ctx>` |
| ✅ | Session wrap | `fixy::session::mint_recorded_session(handle, log, self, peer)` | `RecordableHandle<H>` | `Recorded<H>` |
| ✅ | Session wrap | `fixy::session::mint_crash_session<Proto, Self, Peer>(res, peer_cell)` | `CrashSessionAdmissible<Proto, Self, Peer, Reliable> ∧ SessionResource<Res>` | `CrashWatched<Handle, Self, Peer, Reliable>` over the first handle of `Proto` |
| ✅ | Tier 3 | `mint_stage<auto FnPtr>(ctx, in, out)` | `CtxFitsStage<FnPtr, Ctx>` (≡ `PipelineStage<FnPtr> ∧ IsCtx<Ctx> ∧ StageInputRowAdmitted<FnPtr, Ctx> ∧ StageOutputRowAdmitted<FnPtr, Ctx>`) | `Stage<FnPtr, Ctx>` |
| ✅ | Tier 3 | `mint_pipeline(ctx, stages...)` | `CtxFitsPipeline<Ctx, Stages...>` (≡ `IsCtx<Ctx> ∧ CtxStartsStageThreads<Ctx> ∧ pipeline_chain<Stages...> ∧ effects::is_subrow(^^pipeline_row_union_t<Stages...>, ^^Ctx::row_type)`); `CtxStartsStageThreads` asks for a context that owns `Effect::Bg` or `Effect::Init` | `Pipeline<Stages...>` |
| ✅ | Tier 2→3 bridge | `mint_stage_from_endpoints<auto FnPtr>(ctx, in_ep, out_ep)` | `CtxFitsStageFromEndpoints<FnPtr, Ctx, ConsumerEp, ProducerEp>` (≡ `CtxFitsStage<FnPtr, Ctx> ∧ IsConsumerEndpoint<ConsumerEp> ∧ IsProducerEndpoint<ProducerEp> ∧ IsMovedEndpoint` for each endpoint `∧ StageHandlesMatchEndpoints<FnPtr, ConsumerEp, ProducerEp>`); it takes each handle through `into_handle()` and calls `mint_stage` | `Stage<FnPtr, Ctx>` |
| 🔮 | Tier 4 | `mint_vigil<L, D, C>(ctx, parts...)` | per-component fit | `Vigil<L, D, C>` |
| 🔮 | Tier 5 | `mint_keeper<Vigils...>(ctx, vigils, topo)` | per-Vigil fit | `Keeper<Vigils..., ...>` |
| 🔮 | Tier 6 | `mint_canopy<Keepers...>(ctx, keepers, mesh)` | per-Keeper fit | `Canopy<Keepers..., ...>` |

A handle of an SPSC or MPSC channel goes into a session through `mint_substrate_session` or `mint_endpoint`. `mint_channel` is a deleted function in `fixy/session/Mint.h`, because it gave the two endpoints of one channel to one caller. A test that operates the two endpoints on one thread uses `mint_test_channel` with a test context.

**Passkeys.** A mint builds its product through a key or a door that only the mint can use. `cap_mint_key` controls the construction of `Capability`. A door class with private static members controls each session wrap. `grade_key<Authority>` controls each door of `Graded` that attaches a grade to a value. §XVI ("How a graded wrapper is built") describes `grade_key`, `mint_band` and `mint_recipe_spec`.

**Fresh brands.** A mint takes the brand of its product from a defaulted template parameter, `CRUCIBLE_FRESH_BRAND` or `CRUCIBLE_SCOPE_BRAND` of `include/foundation/Brand.h`, so each call site gets a brand of its own. A parameter pack `Refused` stands before the brand, and the constraint requires that the pack is empty, so no explicit template argument reaches the brand. The result type names the brand through `foundation::brand::undeducible_brand_t`, so the address of the mint with a target type and an explicit specialization cannot deduce it. The rule `fresh-brand` of the quarantine plugin (`utils/tools/quarantine/fresh_brand.cpp`) makes each function template that leaves one of the two routes open a compile error in each build.

### Why the pattern is load-bearing

1. **Single grep target.** `grep "mint_"` finds every authorization point in the codebase. Every cross-tier composition is discoverable in O(1) review time.
2. **Construction-time validation.** The `requires` clause is the type-level proof that runs ONCE at the boundary. Subsequent ops on the returned X are concept-free — full speed, no per-call check.
3. **Uniform shape across tiers.** A production engineer who learns one mint learns them all. A maintainer who adds Tier 7 follows the template. New contributors recognize the pattern instantly.
4. **No naming drift.** `make_*` / `establish_*` / `create_*` / `build_*` are not minters and must not be used for cross-tier composition. They allocate or initialize bare structures; they don't carry the type-level fit-check semantics.

### Discipline rules

- **Every cross-tier composition factory MUST be named `mint_<noun>`.** No exceptions.
- **For ctx-bound mints, the first parameter MUST be `Ctx const&`.** Token mints (which derive authority from a parent token rather than from a ctx) take the parent/source as the first parameter.
- **The `requires` clause MUST be a single concept** (`CtxFitsX<X, Ctx>` for ctx-bound mints, or the equivalent token-validity concept for token mints). Multi-clause requires-lists belong INSIDE the concept definition, not at the call site.
- **Every mint MUST be `[[nodiscard]] noexcept`, and `constexpr` when its body can be constant evaluated.** Two kinds of mint have no `constexpr`. The first is a factory that genuinely allocates: `constexpr` would lie about the runtime cost. The second is a factory whose body can never be constant evaluated, because it reads runtime state such as an atomic, a thread identity or a system call. The build has no `-fimplicit-constexpr`, and `-Winvalid-constexpr` with `-Werror` refuses `constexpr` on such a function. Thus the compiler refuses an incorrect `constexpr`, and the rule `mint` holds only `[[nodiscard]]` and `noexcept`. Never hide runtime state behind `if consteval` to keep the keyword: a constant evaluation would then read a value that the program never has.
- **Returned types are CONCRETE, not type-erased.** `mint_endpoint<...>(ctx, h)` returns `Endpoint<Substr, Dir, Ctx>`, not `auto`-erased-into-virtual. Concept-overloaded specialization downstream depends on the concrete type.
- **Diagnostics route through `foundation::diag::Category`.** A mint that fails its `requires` clause emits a category-tagged diagnostic so user-facing errors stay readable.
- **Internal helpers do NOT use the `mint_` prefix.** The convention marks USER-FACING authorization points; internal detail-namespace helpers carry the trailing-underscore convention (for example `PermissionForkThreads::run_` and `PermissionForkThreads::start_and_join_` in `fixy/concurrent/PermissionFork.h`) so `grep "mint_"` returns only the public surface.
- **Session ctx-bound mints use the permissioned family.** `mint_session<Proto>(ctx, res)` is the empty-`PermSet` shim; `mint_permissioned_session<Proto>(ctx, res, perms...)` is the non-empty `PermSet` form. Both route through the same ctx row gate and local permission-flow closure gate.
- **Every new mint factory MUST ship at least 2 negative-compile fixtures** demonstrating the `requires` clause fires on each kind of mismatch. See HS14.
- **Inventory of every mint** lives in `misc/mint-inventory.md`. `python3 utils/bin/loop derive mint-inventory --write --build-dir build` writes it from the mint records that the quarantine plugin writes into the objects of a build (`utils/tools/quarantine/declaration.cpp`). The rule `mint` reads the same records, and it holds each mint of `include/` to the §XXI flags nodiscard and noexcept, a constraint on a template, and a constraint that gates a context. A row of `utils/ledgers/mint.txt` with the kind of a flag admits that flag of one mint with its reason, and the ledger holds no such row. Each row of the inventory gives the §XXI flags (nodiscard, constexpr, noexcept, a type-level constraint) and the authorization shape (ctx, token or member). It also says whether the constraint of a ctx-bound mint gates its context, and it counts the HS14 fixtures of the mint's own layer. The rule `derived-files` fails when the inventory differs from the records of the build. The rule `mint` also fails on a mint under the HS14 floor that no row of the kind `-` admits.

### Anti-pattern: the runtime registry

Do NOT replace mint with a runtime registry / factory function table / virtual dispatch. The mint pattern is **compile-time-resolved** — every call site has the full type information visible to the optimizer. A runtime registry would defeat EBO collapse, branch prediction, inlining, and the whole zero-runtime-cost claim of the substrate.

---

## XXII. The Quarantine

The quarantine rules move the code outside the base to the types of the base. `misc/01_10_2026_quarantine.md` (the plan) gives the migration. R1 to R17 are the rule ids of the plan.

This section states each rule one time. The other sections refer to it. Some rules apply at this time, and the other rules are planned. The text says "planned" for each part that is not on main.

### The base and the quarantined tree (R1)

The base is `include/foundation`, `include/fixy`, `src/foundation` and `src/fixy`. Each other C++ file of the repository is quarantined, except the files of the two exempt classes below. `utils/rule-table.txt` (the rule table) gives the layers, the doors, the admitted names and the quarantined directories in rows of the rows grammar of `utils/assay/core/rows.py`. Its `layer` rows give the base files, and its `quarantine` rows give the quarantined directories. The longest path of a row decides the class of a file. The quarantine plugin gives an error for a file under the source root that no row of a class holds.

A `host` row gives the files of a host build tool that links a foreign API, and a `kernel` row gives kernel C that a different compiler compiles. The quarantine rule does not apply to such a file, and its row gives the reason. At this time the `host` row holds only the GCC plugin of `utils/tools/quarantine/`, which links the tree API of GCC. Another tool joins only with a row of its own and its reason. The `kernel` row holds the BPF directories under `include/crucible/`, which Clang compiles for the BPF target. A base file that includes a file of either class gets the finding `upward-include`.

A C++ file that the build writes is quarantined too, such as a generated header or the embed unit of a BPF object (`cmake/CrucibleBpf.cmake`). The rule table and each finding name it by `@build/` and its path in the build directory, also when the build directory is outside the source root. The row `quarantine @build/` holds each such file, and the ratchet counts its findings under that name. The plugin gives an error for a file of the build directory that no row holds.

A file outside the base declares nothing in the namespace `foundation` or `fixy`, or in a namespace inside them. A new overload there changes which function a call of the base reaches, and the body of a function that the base only declares replaces the code of the base. The rule `base-namespace` of the quarantine plugin (`utils/tools/quarantine/namespace.cpp`) makes each of these sites a compile error in each build and each mode:
- A declaration in such a namespace, also a redeclaration of an entity of the base
- The definition of an entity that the base only declares, and of a member of a class of the base outside the class
- A using-directive in such a namespace, and a using-directive of the global namespace before a file of the base in the unit.

An explicit or a partial specialization is no site, because the rules `home` and `specialization-home` judge it. A type of a different file extends the base with the members of its own definition, such as the niche protocol of `foundation/core/Choice.h`, and extends a function of the base through an overload beside its own definition. The control `control-known-gaps` of `utils/plants/base-namespace/` pins the routes that the rule does not see.

In the base, each entity that a header of `include/foundation` or `include/fixy` declares has its definition in that header. A unit that includes only the header can give a definition of its own, and a definition of a member or of a friend has the access of the class. The rule `definition-home` of the quarantine plugin (`utils/tools/quarantine/definition.cpp`) reads each such header in its sentinel unit. It gives a line for each of these items:
- A friend that the header does not define
- A definition in a different file of the unit, and a definition of a member or a friend of a class of a different file in the header, or with inline, constexpr or a template in a file of `src/foundation` or `src/fixy`
- An entity with no definition in the unit.

An out-of-line entity has one body in the program, in a source file: a function with external linkage and no inline, constexpr or template, or a static data member with no inline or constexpr. Such a member, friend or function gives no line when its body is in `src/foundation` or `src/fixy`, where §XV rule 3 and the door rule R4 put it. A friend that a home row of the rule table names gives no line either, because the rule `home` refuses each definition outside the paths of its row. A unit cannot see a definition in a file that it does not include. So the plugin gives records of each class that a header declares or defines, and of each body of a base source file. The module of the rule (`utils/assay/guard/engines/plugin/definition_home.py`) joins the records over the build.

A class that a header declares and a different header defines is a finding, and so is a class or a symbol that two files define. A class that no file defines, such as a tag, or a class template whose partial specializations give each body, is no finding. The module refuses a build in which a header of the two layers has no record of its sentinel unit. The rule is in report mode: `utils/ledgers/definition-home.txt` counts the findings of each directory and kind, and each count row gives its reason. The control `control-known-gaps` of `utils/plants/definition-home/` pins a route that the rule does not see.

### The rule for each new line (R6)

In a quarantined file, each line that you write or change holds only objects of base types. The quarantine plugin gives a finding for each of these items in a quarantined file:
- An object of a std type, also through a typedef of the base
- A std name that no `admit` row of the rule table holds
- A call of a C library function, a use of a C library variable, and an object of a C library struct, union or enumeration
- A raw object pointer, a raw function pointer and a C array
- A new-expression and a delete-expression
- A call of a builtin of GCC, and an asm statement
- An expansion of `assert`.

The plugin examines each use at its spelling location. A token that a macro of a system header spells counts at the place where the quarantined file uses the macro. A token that a macro of a quarantined file spells counts in the body of the macro. It also counts at each place where a different quarantined file uses the macro. A base template that a quarantined file instantiates gives no finding. The lines that a change does not touch can stay as they are. A new quarantined file has no finding. The rule `quarantine` holds this rule for each directory and kind, so a review holds it for each line (The ratchet).

Each header outside the source root is a library header, also a header of a third-party library that `-I` names with no system flag. A class, a function or a variable in the global namespace of such a header is part of the C library for the rule above, and a name in a namespace of it counts as a std name.

An unevaluated operand is code too, and each item of the list above in it is a finding: the operand of `sizeof`, `alignof`, `noexcept` and `decltype`, a type trait, a requires-expression, the condition of a `static_assert` in a template, a concept and a requires-clause. The front end folds an `alignof`, a `noexcept`, a type trait, a requires-expression, a `static_assert`, a template argument and a constant initializer while it parses, and the walk of a body sees no name in them. The plugin reads each library name of the source from the event of the parser, and the walk judges each name that it does not read itself (the folded names of `utils/tools/quarantine/owner.cpp`). A reflection names its entity: `^^std::vector` names `std::vector`, and `^^std` names the namespace, as a using-directive does. A splice of a library entity is a use of the entity, also when the source spells no name of it. An overload set in an unevaluated operand has no argument count, so a row with an arity does not admit it. A name that only argument-dependent lookup finds in a folded expression gives no event. The control `utils/plants/quarantine/control-known-gaps/` of the plugin witness pins that gap.

A placeholder in a template, such as `auto mapped = mint(owner);` with a dependent initializer, declares an object of the type that each instantiation deduces. When that type holds a library class, the finding is at the placeholder, as it is outside a template. A type that a template parameter gives is no finding in the instantiation, because the code spells it where it names the template. A member that a call names through such a type is a finding at the member, such as `items.push_back(1)` for a `std::vector`. The template spells the member. An explicit temporary, such as `std::vector<int>{1, 2}` that the code passes to a template, names its class where the source spells it. An implicit conversion of an argument names nothing at the call. A using-declaration names the entity that it brings into scope, a using-enum-declaration names its enumeration, and a using-directive names its namespace. The front end keeps no tree with a location for the two forms at namespace scope, so the plugin reads them from the event of the parser.

### The base kinds

A base file gets the base kinds of the rule `quarantine` in its sentinel unit (the base kinds of `utils/tools/quarantine/plugin.h`). The plugin reads each declaration and each expression of the file with the admit rows of the language, as it reads a file of the language. A std name or a C library call that those rows do not admit is a finding of the kind `base-std-entity` or `base-c-library-call`. An object of a library type is a finding of the kind `base-std-object` or `base-c-library-object`. A raw pointer, a C array, an allocation and a builtin are no finding, because the base holds them.

A finding of a base kind is no error in a file with the mode `report`, and the ledger of the rule `quarantine` counts it. Its count can only decrease.

A door file admits the declarations of its own door header (the door admission of `utils/tools/quarantine/plugin.h`). Decision D12 of the plan keeps some calls in the C library, each in its door. In a source file that a `door` row names as its owner, a use of a declaration of the include closure of its own door header gives no finding of the kinds `c-library-call` and `c-library-object`, or of their base kinds. A call of such a function is a record `symbol` of the library code, and not a record `call`, so the rule `artifact-symbols` still reads its symbol. The closure counts, because the C library declares a type such as `struct sigaction` in a header of `bits/`. The closure is each file that a directive of the door header names, and each file that a directive of such a file names, also through a directive that an include guard stopped. So the order of the includes does not change it: a header of libstdc++ can enter `<pthread.h>` before the door file includes it. The closure follows only the directives of the headers of the C library, so the closure of `<contracts>`, the door header of `src/foundation/ContractHandler.cpp`, is that header alone. libstdc++ wraps some headers of the C library, such as `<stdlib.h>`: the directive enters the wrapper, and the wrapper enters the header of the C library through `<cstdlib>`. So the closure also starts at the header of the C library that a `door` row of the file names, when the unit entered it. A header that a different `door` row names is not in the closure: `SIGSTKSZ` of `<signal.h>` calls `sysconf` of `<unistd.h>`, and that call stays a finding. The same use in each other file stays a finding, and so does a use in the door file of a declaration of a file outside the closure. The plant `plant-door-admission` of the rule `quarantine` holds the two sides, and the control `control-door-admission` holds the door alone.

### Callers of a changed API

This rule applies to a quarantined caller that changes only because a base API changed. In that caller, change only the lines that the API change makes necessary. Such a line can keep a std type or a std name that no base type replaces at this time. The finding count of the file must not increase. The report of the change lists each such line.

Such a line adds no std object, raw pointer or C array. Each part of a line that you replace, and each line of new logic, has no finding.

### The opt-out region (R7)

R6 does not apply in an opt-out region. A region is permitted only for one of these reason classes (plan §16):

| Reason class | Where |
|---|---|
| `ABI:` | A boundary of a foreign ABI, such as the PyTorch dispatcher, `LLVMFuzzerTestOneInput` and `main(int, char**)` |
| `C-HEADER:` | A header that a C compiler also compiles, such as a BPF event struct |
| `PROBE:` | A test of a raw behavior, such as an attack test |
| `ORACLE:` | A differential test against the standard library |
| `MEASURE:` | A bench measurement that must use raw timing, such as an `asm volatile` fence |

The reason text starts with its class and its tag, such as `PROBE[moved-handle-use]: `. The tag is words of lowercase letters and digits joined by hyphens, in at most 32 bytes. It names the region in the ledger, so a change of the words of the reason keeps the row. No two regions of one directory have the same class and tag. A region includes only the smallest span that its reason makes necessary. A region does not replace a missing primitive (R8). A `region` row of the rule table gives the places of each class, and the plugin refuses a region outside them (`utils/tools/quarantine/regions.cpp`).

A region says that its lines must use a raw type or a raw call. It says nothing about the life of a borrow in them. Thus the text of a region names each other kind that the region covers, after the tag, such as `PROBE[spent-handle](moved-use): reason`. Those are the kinds of a borrow, a move, a linear value, a brand, a forged proof, a forged number of an enumeration (`enum-cast`), a contract and shared state. A finding of such a kind that the region does not name is a finding as outside of a region. No region covers a function with a fast-math option. The column `COVER` of `utils/tools/quarantine/kinds.def` gives the answer for each kind, and a kind with no answer does not compile. Correct the code first, and name a kind only when the reason can say why the code is right. The reason of a borrow kind says who holds the storage and until when. The plugin refuses a name that is no such kind, and its error lists the names. Only a `PROBE:` region, which stands only in `test/`, names a kind of the forge route: a specialization outside its home, a declaration in a namespace of the base, or a brand that a caller can name.

The findings of each named kind have an `opted-out` row of their own, with the key `CLASS[tag](kind)`. A name that covers no finding fails the rule `quarantine`. A finding can stand in one configuration only, so a build does not judge such a name alone. The name has a use when the build counts a finding of it, or when the ledger holds a row of it. The reduce of the gate reads the counts of each configuration and of the preset `vessel`. When none of them counts a finding, the reduce removes the row, and it refuses the round with the name of the region.

`CRUCIBLE_I_KNOW_WHAT_IM_DOING("CLASS[tag]: reason")` of `include/foundation/Quarantine.h` opens a region, and `CRUCIBLE_END_I_KNOW_WHAT_IM_DOING` closes it. The build defines `CRUCIBLE_QUARANTINE_ACTIVE` with the plugin, and the macros then expand to the pragmas of the plugin. The plugin refuses a raw `#pragma quarantine` in a file under the source root, a region macro that a quarantined file defines, and a reason that does not start with its class, its tag and a word. A region holds each line from its begin macro to its end macro, so the plugin refuses other code on the line of a region macro. It also refuses a region in a file of the language, because each finding there is an error in each build. The plugin reports each region of a unit, and the rows of the kind `region` of `utils/ledgers/quarantine.txt` count the regions of the compiled files, one row for each directory and reason. The rule `quarantine` (the test `guard_plugin`) fails for a region with no row. The number of regions can only decrease, and only `guard write --rule quarantine --admit` adds a region. The quarantine ledger also counts the findings that the regions cover, with the kind `opted-out`, by the directory and the reason of the region (The ratchet). A region that covers more code and hides more findings fails the test `guard_plugin`, until `guard write --rule quarantine --admit` writes the new count.

### Extend the base (R8, R9)

When a quarantined line must use a primitive that the base does not have, the base gets the primitive. One owner changes `include/foundation/core/` and `include/fixy/Core.h`. Send that owner the operation and its call site.

The owner adds the primitive to `include/foundation/core/`, and `include/fixy/Core.h` gives its name in namespace `fixy` through a using-declaration. The primitive is part of one of the ten families of plan §11: Choice, Record, Region, Ref, Atomic, Scalar, Report, Os, Protocol and Check. Do not write a std type, a std function, a raw pointer or a C array in its place.

### The design bar of the base

The base (`foundation` and `fixy`) is a language in C++. All the code of Crucible will use this language, and no other language. Each family gets its full design, and not only the operations that the tree calls at this time. This decision of the owner (2026-10-02) replaced an earlier rule of the plan, which gave a type only the operations that the tree called. R9 and plan §17 state the bar.

Each type of the base has these properties:
- **One interface.** The families use the shared verbs of plan §11.1. One meaning has the same name in each family, and no two names have almost the same meaning.
- **Safe.** Code that compiles cannot cause undefined behavior through the base. An operation that has no result for some inputs gives an `Option` or a `Result`, or it takes a proof value. Examples of a proof value are an index of an index type, an extent and a brand. No behavior changes with a flag, an optimization level or a preset.
- **No effect that the call site does not show.** An allocation takes the `Alloc` capability. The base has no global state, no locale, no `errno` and no exception path. The same inputs give the same results.
- **Zero cost.** Each hot-path operation compiles to the same instructions as the code that it replaces, and the disassembly shows it. The proof of safety is in a type, and not in a branch.
- **A minimum of dependencies.** The base uses only the header allowance of R2 and the builtins of R3, and it includes no other header. A std item can add a header, a runtime symbol or a meaning that changes with a flag. Then the base makes its own version of the item.
- **The methods that are known as safe in 2026.** The base uses ownership and borrows, typestate, capabilities, and checked and saturating arithmetic. Its sum types have a match that must handle each case, and its types hold their bounds.

### The families on main

`include/foundation/core/` holds the first part of seven families: Choice, Record, Region, Ref, Atomic, Report and Scalar. `include/fixy/Core.h` gives their public names in namespace `fixy`. Os, Protocol and Check are planned. The other types of the seven families are planned too. If the code and plan §11 do not agree, the code is correct:
- `Option` has no `consume()`. Its fatal unwrap is `expect(reason)`. A loop of zero or one turns, `match()`, `value_or()`, `ok_or()` and `CRUCIBLE_TRY` are the other operations that read the payload.
- `OneOf<Ts...>` of `include/foundation/core/OneOf.h` holds one value of 2 to 255 alternatives, and it has no empty state. `is<T>()`, `expect<T>(reason)` and a `match()` with one arm for each alternative read it. A temporary `Option`, `Result` or `OneOf` has no borrow match, because an arm could give a reference into it. `which()` gives the index of the active alternative as an `Index<N>`, and `get<T>()` lends the active alternative as an `Option` of a `Ref`, with no `Ref` of a temporary.
- `cas_acq_rel(expected, desired)` of `Atomic` gives a `Result<Unit, CasRefusal<T>>`. The error holds the value that the cell held.
- `Atomic<T>` accepts a value that is trivially copyable, has one bit pattern for each value, and has lock-free atomic operations. `Atomic` rejects a type with padding and a floating-point type. It also accepts a value whose type states a word beside its own definition through `atomic_word<T>`, such as a value that keeps an invariant, and an `Option` of such a value. Only a cell makes a value from a word, because `from_word` takes the key `atomic_word_key<T>`.
- The only relaxed operation of `Atomic` is `load_owned(writer)` of a cell of one writer, `Atomic<T, SoleWriter<Role, Brand>>`. The type of the cell names its writer, and each write of the cell takes the proof of that writer. Such a cell has no read-modify-write operation. `mint_sole_writer<Role>()` is the one door to the proof, and each call site of the door gives a fresh brand.
- Each run-time check of a family calls `fatal()`, and `fatal()` ends the process in each build. The contract semantic has no effect on it, also in a unit that takes `CRUCIBLE_CONTRACT_IGNORE_OPTIONS`.
- The Region family gives `Index<N>` (`Index.h`), `FixedArray<T, N>` and `HeapArray<T, Place, Align>` (`Array.h`) and the free operations of `Algorithms.h`. `fixy/Core.h` gives `FixedArray` as `fixy::FixedArray`.  `all_of` and `any_of` stay in namespace `foundation::core`, because `fixy/Predicates.h` declares `fixy` names of its own. `Text.h` declares the loop and `window` of a `TextView`, and `Region.h` defines them. `Region.h` declares `get` of a `View`, and `Array.h` defines it, because `Region.h` does not include the Ref family. For the same reason, `Array.h` defines the ranges of `enumerate()` and the free function `zip`, whose elements are Records of Refs. `mint_heap_array(alloc, count, fill)` is the one door of a `HeapArray`. `List.h` gives `FixedList<T, N>` and its error `Full<T>`, which holds the value of a linear element. `Branded.h` gives `mint_branded_scope(view, body)`: the body gets a `BrandedView` with a fresh brand, whose `index`, `indices`, `at` and `enumerate` use a `BrandedIndex<Brand>` of 4 bytes. `at` does no check, and that is sound only when no `BrandedIndex` leaves its scope. Each instance of the mint has one brand, so a static local of a generic body can keep an index for a second call of the same instance. The mint marks its brand with `CRUCIBLE_SCOPE_BRAND`, so the rule `brand-escape` makes that static local a compile error in each build (§L0, the fixture `neg_branded_scope_static_local`).
- `fixy/Core.h` gives `checked_*`, `wrapping_*` and `saturating_*` of the Scalar family in namespace `fixy`. The Scalar family is the one integer arithmetic set of the base. `foundation/core/Checked.h` holds only the compile-time capacity gates `safe_*`.
- A `Record` takes no reference part, so a pair of an index and an element holds a `Ref` or a copy. A structured binding gives out the parts, and a binding in a quarantined file gives no finding. A `Record` with a floating part has no `==`, and it compares through `<=>`.
- `include/foundation/core/Verbs.h` holds the shared verbs of plan §11.1 and the protocol check of plan §10.2 (item 9). The check file of each family states its family list one time. `CRUCIBLE_CLOSED_SURFACE(list, Type, Grants...)` reads each public member of the type and of its public bases by reflection. It refuses each member that is no shared verb, no language protocol and no name of the list. A member type and a data member are public members too, and only a grant gives a dereference or the cursor of a loop.
- The file of a `Site` is a path from the source root, and a file of the build directory starts with `@build/`. The macro prefix maps of `crucible_relocatable_objects()` (`cmake/Ccache.cmake`) give that path to `__FILE__`, `std::source_location` and `std::meta::source_location_of` too, with and without ccache. So two checkouts and two build directories give the same text of a report. The build gives no `-ffile-prefix-map`, because that option also sets the debug maps, and the debug maps of the same macro keep the objects of two build directories the same. A gdb that starts outside the build directory finds each source file after `set substitute-path . BUILD_DIR`.

### Clean cuts (R10)

Each change moves each producer and each consumer of an API at one time. It keeps no shim, no alias of an old name and no old path.

### The layers and the include policy (R2, R3)

The `layer` rows of the rule table give the layers of the base, from F0 floor to X7 check, each with a rank. A base file can include a header of its own layer and of each layer with a lower rank. It cannot include a header of a higher layer, or a file outside the base.

The `allow` rows give the headers outside the source root that each layer can include. A layer also gets the `allow` rows of each lower layer. An `allow` row with `until FAMILY` names the family of the base that replaces its header. Each include of such a header is then a finding of the kind `replace-pending:HEADER`, and the ratchet refuses a new one. Each runtime std header that a base file includes has such a row on the lowest layer that includes it. A file of the language reads no row with `until`, so such an include is an error there. The rows of F0 floor are the allowance of R2. Of `<utility>`, R2 permits only the casts, `declval` and the index sequences. Other names of `<utility>` that the base uses at this time are `std::exchange`, `std::pair`, `std::in_place`, `std::to_underlying`, `std::cmp_less`, `std::in_range` and `std::swap`. Outside the files of the language, the rule `quarantine` counts each such name with a base kind (The base kinds). The audit can make the allowance shorter. Only the owner can make it longer.

The floor is the set of std headers that the language itself needs. GCC refuses each feature below when the unit does not include its header. In the end state, a base file includes no other std header:

| Header | The feature that needs it |
|---|---|
| `<meta>` | Each query of reflection. The operator `^^` and a splice need no header |
| `<compare>` | The operator `<=>`, whose result is a type of the header |
| `<initializer_list>` | A loop over a braced list |
| `<new>` | Placement `new`. The name `std::align_val_t` needs no header |
| `<contracts>` | The parameter of the violation handler. A contract needs no header |
| `<coroutine>` | A coroutine. No base file has one |
| `<utility>` | `std::tuple_size` and `std::tuple_element`, which a structured binding of a class reads. Also `std::move` and `std::forward`, because three warnings of GCC and the borrow check know them by name |

`<cstddef>`, `<cstdint>`, `<type_traits>` and `<concepts>` are not in the floor. Their rows stay until the base has names of its own for the integers and the traits. A trait builtin of GCC cannot stand in the signature of a function template, so the base needs a class or a variable over it.

When a builtin gives a function, the base uses the builtin and not a header (R3, and rule 4 of §XV "Compile time"). A new header becomes part of an allowance only if the five conditions of plan §12 hold. The plan removes each other std header from the base. After that, no layer includes `<thread>`, `<chrono>`, `<filesystem>`, `<fstream>`, `<sstream>`, `<iostream>`, `<functional>`, `<memory>`, `<ranges>`, `<algorithm>`, `<set>`, `<map>`, `<unordered_map>`, `<mutex>`, `<any>`, `<variant>`, `<expected>`, `<optional>`, `<system_error>`, `<charconv>`, `<format>`, `<regex>`, `<cmath>`, `<source_location>` or a third-party header.

The plugin gives a finding for each include that does not obey a rule of this subsection or of R4. The enforce rows of the four base directories make each such finding a compile error in each build (The plugin modes and the enforce rows). The rules `layer-boundary` and `layer-residual` read the same table, and they put the layers together into the three layers of §XVI: the rank of a project root is the lowest rank of its layers.

### The doors (R4, R5)

Only the files of the two door directories can include a system header, a Linux UAPI header or a glibc header. The door directory of fixy is `include/fixy/os` and `src/fixy/os`. The door directory of foundation is `include/foundation/os` and `src/foundation/os` (decision D16 of the plan). Its floor part is the layer F0_os, below the families. It holds `foundation::os::raw_syscall` of `foundation/os/Syscall.h`, the one system call instruction of x86_64 and aarch64, and the kernel floor of `foundation/os/KernelFloor.h`. It also holds the argument words of `foundation/os/OpenFlags.h`, `foundation/os/FutexWords.h`, `foundation/os/MapWords.h`, `foundation/os/SchedWords.h` and `foundation/os/MemoryPolicyWords.h`, and the start-up check of `src/foundation/os/Syscall.cpp`. The routes of a build with ThreadSanitizer in `src/foundation/os/Intercepted.h` and `src/foundation/os/Intercepted.cpp` are part of it too, with the calls `fork`, `waitpid` and `_exit` of the C library in each build. Its door part is the layer F0_doors, above the families: the error type `foundation::os::Errno`, the file door `foundation::os::read_file`, the directory door `foundation::os::for_each_entry`, the path `foundation::os::PathText` that a program builds at run time, the auxiliary vector door `foundation::os::read_auxiliary`, the guarded memory door `foundation::os::map_guarded_region`, the abort door `foundation::os::abort_process`, the child door `foundation/os/ChildProcess.h`, which starts, reads, waits for and ends a child process for the process door of `fixy/os/Process.h`, the sink write of the Report family, and the bodies of the allocation door of the Ref family (`foundation/core/Heap.h`, `src/foundation/os/Heap.cpp`). Each door that can fail returns a `Result` with the error `Errno`. The topology probe of `src/fixy/os/Topology.cpp` reads sysfs and /proc through these doors. An owner row of the rule `syscalls` admits a call of the primitive only in the two door directories, and the ledger of the rule gives the claim of each call. The deny rows of the rule table hold each system call that the base does not issue raw, because the C library owns its state. The kind `denied-syscall` refuses a raw call of one. In a build with ThreadSanitizer, the primitive tells the sanitizer of each call that can block (rule R18 of the plan). A read or a write goes to the function of the C library. A futex call stays raw between the system call hooks of the sanitizer, because the C library has no function for it. The futex door of `fixy/os/Futex.h` waits on a word and wakes its waiters through the primitive, and the blocking gate of `fixy/os/SpinLock.h` sleeps through that door. The descriptor door `src/fixy/os/Fd.cpp`, the file door `src/fixy/os/Fs.cpp`, the map door `src/fixy/os/Mmap.cpp` and the io_uring door `src/fixy/os/Io.cpp` issue the primitive too, so `fixy/os/Fd.h`, `fixy/os/Fs.h`, `fixy/os/OwnedMmap.h`, `fixy/os/Mmap.h` and `fixy/os/Io.h` include no system header. The affinity door of `fixy/os/CpuPinned.h`, the scheduling door of `fixy/os/Sched.h` and the memory policy door of `fixy/os/NumaPlacement.h` issue their calls through the primitive too, in `src/fixy/os/CpuPinned.cpp`, `src/fixy/os/Sched.cpp` and `src/fixy/os/NumaPlacement.cpp`. A grant row of the rule table names a file and the type alias that grants each system call of its code, and the rule `syscalls` refuses each call that one of the two sets does not hold. A door function that issues one system call NAME out of line has the name NAME_sys, so the rule `syscalls` counts a call of it as a call of NAME in a grant set. A call of the primitive with the enumerator NAME is a use of NAME for an owner row. The ledger of the rule `syscalls` holds one set of rows, as the quarantine ledger does, and a raw call of an arm that only one build kind compiles has a row in that set. The plan moves each door of fixy onto the primitive.

A raw system call has no fallback of the C library. `foundation::os::minimum_kernel()` gives the largest release that a call of the enumeration `foundation::os::Syscall` needs, and the start-up check of `src/foundation/os/Syscall.cpp` refuses an older kernel before main (§XIV). A feature call does not count: `renameat2`, `copy_file_range`, `io_uring_setup`, `io_uring_enter` and `sched_setattr` give the error `enosys` of an older kernel to the caller of their door (the feature calls of `foundation/os/KernelFloor.h`). Each such header has one owner file, its door. A `door` row of the rule table names the door of a header, and only that file can include the header. glibc stays the process runtime: startup, thread-local storage, thread start, `malloc` and `dlopen`.

A door is one source file, and its unit holds the system declarations of one family. The rule `door-unit` of the quarantine plugin (`utils/assay/guard/engines/plugin/door_unit.py`, the test `guard_plugin`) holds these two parts of R4:
- An include of a door header by its owner gets the kind `header-door` when the owner is a header. Each unit that includes such a header also gets the system declarations of the door
- The include closure of a door file holds the Linux UAPI headers or the headers of the C library, and not the two families, because some of their declarations conflict. The closure is the door file and each file of the source root that a file of the closure includes. The include that adds the second family gets the kind `mixed-headers`, at the directive of the door file that starts the path to it. A header of the C++ library or of the compiler is in neither family, and the closure does not go through a header outside the source root.

The owner of each door row spells an include of its header. The rule reads the parse tree of each owner, with each preprocessor arm, so a door include in an arm of one build counts in each build. A door row whose owner does not exist or does not spell the include is stale and an error, and no ledger row admits it.

`utils/ledgers/door-unit.txt` holds the findings of today, each row with its reason, and its counts can only fall. At this time, two doors are headers of `include/fixy/os/`: `Socket.h` and `Time.h`. `Socket.h` includes the two families. `Time.h` stays the door of `<linux/ptp_clock.h>`, because `PtpClockReader::caps()` returns `::ptp_clock_caps`. Each row names the slice of the plan that moves its door into a source file of `src/fixy/os/`.

At this time, each system header that a base file includes has a `door` row. A base file that includes a system header with no `door` row gets a finding of the kind `layer-header`. `<pthread.h>` has the door `src/fixy/os/RawThread.cpp`, the raw start and the raw join of `fixy/os/RawThread.h`. The thread door `src/fixy/os/ThreadTasks.cpp` starts and joins each thread of the base through it. `<errno.h>`, `<unistd.h>` and `<sys/wait.h>` have the door `src/foundation/os/Intercepted.cpp`: the routes of a build with ThreadSanitizer, among them `wait4` and the `_exit` of the child door `foundation/os/ChildProcess.h`, and the call `fork` of the child door in each build. `<signal.h>` has the door `src/foundation/os/Intercepted.cpp`, for the routes of the signal door in a build with ThreadSanitizer, `<sys/prctl.h>` the same door, for the name of a thread in a build with ThreadSanitizer or AddressSanitizer, `<stdlib.h>` the door `src/fixy/os/ExitHooks.cpp`, and `<time.h>` the door `src/fixy/os/MonotonicClock.cpp`. Each other include of a header with a door is a finding of the kind `door-header`. The ratchet counts these findings, and their count can only decrease.

The session watch of `fixy/session/Watch.h` keeps its cold code in `src/fixy/session/Watch.cpp`, which includes no system header. Rule R20 of the plan, as the owner amended it on 2026-10-11, lets a door change a signal disposition only in a call that takes an Init context, or in its own handler to put back the disposition that such a call replaced. So the hooks of the watch install only through `mint_watch_hooks`, which takes an Init context, and a claim of a session installs none. The mint calls the signal door `fixy/os/Signal.h`, the exit hook door `fixy/os/ExitHooks.h` and the fork hook of the thread door. The signal door sets an alternate signal stack on the thread that installs the handlers, and the thread door sets one on each thread that it starts, from the guarded memory door. A thread that the base does not start gets no alternate stack.

No system type is part of a public signature of a door. An integer typedef of the C library, such as `::off_t`, is a system type too. At this time, ten public signatures of the doors do not obey this rule:
- `fixy::time::clockid_for` returns a `::clockid_t`
- `fixy::fs::mint_file`, `fixy::fs::mint_durable_truncate_file` and `fixy::fs::mint_durable_append_file` take a `::mode_t`
- `fixy::mmap::mint_mmap`, `fixy::OwnedMmap::mint_region` and the two overloads of `fixy::io::zerocopy_transfer` take an `::off_t`
- `fixy::OwnedFile::get()` and `fixy::OwnedFile::release()` return a `std::FILE*`, a struct of the C library.

Slice 4.1 of the plan removes each of these. A base record replaces each struct, and a base type replaces each integer typedef of the C library. In the same slice, each door returns a `Result` with the error type of the Os family.

Under R5, no object of `libcrucible.a` uses a libstdc++ symbol or a C runtime symbol outside a short allowlist. The same rule applies to each binary other than the vessel library. The plan adds a link guard for R5 at the S4 gate.

Until that gate, the rule `artifact-symbols` (`utils/assay/guard/engines/elf/artifact_symbols.py`, the test `guard_artifact_symbols`) holds R5 as a ratchet. `utils/ledgers/artifact-symbols.txt` holds the imports of each static library of the root. An import is a name that an object of the archive references and that no archive of the root defines. The ledger holds one set of rows, and the set judges each build (the set of `utils/assay/guard/engines/elf/one_set.py`). A Debug build, a Release build and a build with a sanitizer give other imports, and the set holds the imports of each of them. Each build is judged against the full set. A new import fails the test. A row whose import goes passes. A write from one build keeps the row, because a different build can give the import. The reduce of the gate removes a row of an import that no build of the gate gives (§XXII "The ratchet").

The first provider that defines an import is its owner, in this sequence: the `libstdc++.so` of the compiler, the files of the runtime of the compiler in the sequence of a link, each archive of a link line of the build, the start files and the end files, each shared library of a link line, and the sanitizer runtimes. The runtime is `libm.so.6`, `libgcc_s.so.1`, `libgcc.a`, `libatomic.so`, `libc.so.6`, `libc_nonshared.a`, the dynamic loader and `libgcc_eh.a`. A sanitizer runtime owns a name only when no other provider defines it, and its import gives no row. An import that no provider defines is an error, and no row admits it. The entity of an import is its name, with no version. A version changes with the C library of the host and not with the code: `memcpy` has the version `GLIBC_2.14` on x86_64 and `GLIBC_2.17` on aarch64.

The mark of a row gives the family of its owner. An import of `libstdc++.so` has the mark `allow` for the allowlist of plan §13.4, and `ratchet` for each other name. R5 gives `libfoundation.a` no symbol of libstdc++. Each such import of foundation then has the mark `ratchet`. An import of the runtime has the mark `libc-allow` for the allowlist of its library, and `libc-ratchet` for each other name. A call that GCC makes itself, such as `memcpy` and `__stack_chk_fail`, has the mark `compiler-ratchet`, and a function of the support library of GCC, such as `__udivti3`, has the mark `support-ratchet`. The row of such a mark holds the count of the members of the library that import the name, and the count can only fall. For `memcpy`, `memmove`, `memset`, `memcmp` and `__stack_chk_fail`, which GCC gives nearly each unit, the count is the presence of the import in the library: 1 or 0. So a new member that imports `memcpy` in a library that already imports it raises nothing, and a first import of `memcpy` in a library with no row is refused. Decision D12 of the plan keeps some calls of glibc in the base, each in one door: a member of `libfoundation.a` or `libfixy.a` (`DOOR_CALLS`). Such a call has the mark `libc-allow` only when each member that imports it is the member of its door, such as `pthread_atfork` from `Fork.cpp.o`. `malloc`, `calloc`, `aligned_alloc` and `free` from `Heap.cpp.o` are door calls only in a build kind with the word `asan` or `tsan`, because each other build takes its blocks from the allocator of the base (`cmake/HeapDoor.cmake`). `read`, `write`, `wait4`, `_exit`, `sigaction`, `raise` and `kill` from `Intercepted.cpp.o` are door calls only in a build kind with the word `tsan`, and its `fork`, `mmap`, `munmap`, `prctl` and `__errno_location` are door calls in each build. Each other import of a door call, also in a library outside the base, has the mark `door-ratchet`. A person writes its row, with the code of the call and the slice of the plan that moves it as its reason. The allowlist of `libcrucible.a` and of each other library of the root holds `__cxa_atexit`. An import of an archive of a link line has the mark `static-ratchet`. An import of a start file has the mark `crt-allow` for `__dso_handle` beside an allowed `__cxa_atexit`, and `crt-ratchet` for each other name. An import of a shared library of a link line, such as `libbpf.so`, has the mark `host-ratchet`.

The abort door of the base is `foundation::os::abort_process()` of `foundation/os/Abort.h`. Its door file `src/foundation/os/Abort.cpp` calls no function of the C library, and it includes no header of the C library. The contract handler, the fatal exit of the Report family, the failure arm of the assertion macros, the default diagnostic sink and the aborts of a permission pool end there. The door does the steps of `abort` through the signal door of `foundation/os/SignalDoor.h`, with a `SignalKey` that only its file makes. It unblocks `SIGABRT` and sends it to the calling thread, so a handler of the signal, such as the abort probe of the tests, runs first on that thread. It then puts the default action on `SIGABRT` and sends it again, and it ends the process with `exit_group(127)` after a trap. R20 names it as the one door that resets the disposition of `SIGABRT` (the owner decision of 2026-12-20). In a build with ThreadSanitizer, the read and write functions of R18 in `src/foundation/os/Intercepted.cpp` call `read` and `write` of the C library. The diagnostic sink of `foundation/diag/Runtime.h` and the emitter of `foundation/diag/JsonEmitter.h` write through the sink write of the Report family, with no stdio, and the base reads no environment variable for the format of a diagnostic.

Each compile of the tree gives the quarantine plugin the argument `library-records=on`. An RTL pass of the plugin then reads the instructions of each function that the unit compiles, after the pass `shorten` of GCC (`utils/tools/quarantine/body.cpp`). A function is library code when its declaration is in a file that is not under the source root. The pass writes the records of the library code into the section of the object. Each record has the tag `library-records` in the place of a rule, and no rule of the registry counts the records:
- `inlined`: a body of a library function that the code of the tree inlines, at the call site, with the name of the function and no template arguments
- `call`: a call of a library function by the code of the tree, with the assembler name of its symbol and the name of the function
- `reference`: a library variable or the address of a library function that the code of the tree names, with the same two names
- `symbol`: each other symbol that the code of the tree can import, with its assembler name. Examples are a call in an inlined library body and a call that the compiler adds.

The rule `artifact-symbols` also explains each import of a member of an archive with the records of the member (the hidden imports of `artifact_symbols.py`). A record connects the member to its symbol, and a relocation of a connected section connects it to more names. An import that a live section names and that no record connects to has the kind `hidden-import`, and no row admits it. A dead local function and a section with no named symbol, such as the type data of UBSan, are no live section. A call that the compiler adds itself, such as `memcpy`, takes no record. A member with no section of the plugin in an archive with such sections is an error. On 2026-10-09, the Debug, Release, TSan and UBSan-strict builds held no hidden import.

The rule `artifacts` (`utils/assay/guard/engines/elf/artifacts.py`, the test `guard_artifacts`) holds the link facts of each executable, shared library and module of the target `all`, and their hardening properties (§V). The first directory of the source directory of the target gives the group of the artifact: `vessel`, `benches`, `tests`, or `tools` for each other directory. A fact is a kind and an entity. The kinds are each needed library, each directory of the run path and each archive member from outside the build directory. The rule reads no fact that changes with the host and not with the code, such as the interpreter, a needed version or a text of `.comment`. The rule reads the archive members from the map of the link (§V). mold names a member in the map only when the member keeps a section in the output, such as a debug section. A member with no section after `--gc-sections` then gives no fact. The host of the build must give each directory of a run path, after the expansion of `$ORIGIN` to the directory of the artifact. A run path directory that the host does not give is an error. An empty part, a relative part and a part with a `$` other than `$ORIGIN` are errors too. No ledger row admits such an error or a missing hardening property, and `guard write` refuses a build with one.

`utils/ledgers/artifacts.txt` holds each fact of each group with the count 1, in one set of rows that judges each build, as the ledger of the rule `artifact-symbols` does. The paths of the compiler and of the build directory have the words `{toolchain}` and `{build}`. A new fact fails the test. A row whose fact goes passes. A write from one build keeps the row, and the reduce of the gate removes it. `guard write --rule artifacts` writes a new fact only with `--raise` and its reason, such as a new library on a link line.

`python3 utils/bin/guard bom --build-dir DIR ARTIFACT` (`utils/assay/guard/bom.py`) prints the bill of materials of one static library, program, shared library or module of a build, and writes nothing. ARTIFACT is the name of a target or the path of its file. The command prints five layers:
1. The imports, each with the file that gives it and its version
2. The bytes of each class of code, from DWARF, with the largest library bodies
3. The calls that GCC adds to the code itself, such as `memcpy`, `__stack_chk_fail` and `__cxa_guard_acquire`
4. The link facts of the rule `artifacts`
5. The findings of the quarantine plugin in the objects of the artifact, and the count of each kind of record of the library code.

For a static library, layer 1 also gives the family and the mark of each import (rule `artifact-symbols`), and the line of the source of the first record that names the import. A layer that cannot be read gives one line, and the other layers stay. On 2026-10-09, the command took 0.6 s to 1.5 s for an artifact of the Debug build.

`utils/assay/readers/library_bytes.py` gives the measure of layer 2. `utils/assay/readers/dwarf.py` reads the DWARF 5 of each object, and the package uses no other DWARF reader. Each concrete function and each inlined body has exclusive bytes: its bytes less the bytes of the inlined bodies in it. The declaring file of its origin gives its class: our code, libstdc++, another file of the toolchain, a system header, or a body that the compiler makes. The library bytes of an archive are the exclusive bytes of libstdc++, the toolchain and the system headers. A body in a COMDAT group counts one time in each archive, as a link keeps it.

### The admitted list and its audit

The `admit` rows of the rule table (the admitted list) give the std names that a quarantined file can use. `utils/admitted-audit.txt` (the audit table) gives one row for each `admit` row and for each candidate of plan appendix A. Each row has one of four verdicts:
- KEEP: the name passes the five checks of plan §8.2 (flags, predictability, safe use, use and cost)
- KEEP-RESTRICTED: the name passes with a limit that the plugin must apply. The row gives the limit, and the restriction words of its verdict are the restrictions of the admit row. The rule refuses an admit row with other restrictions
- REPLACE: a family replaces the name. The row gives the family. The admitted list keeps the name until that change is on main. Each use of the name in a quarantined file is a finding of the kind `replace-pending:NAME`, so the ratchet refuses a new use
- DROP: the name has no use, or no safe use.

The owner approved each verdict on 2026-10-02. `test/layer/admitted_flag_matrix.cpp` holds a `static_assert` for each property of each name. The build compiles it under each flag set. The rule `admitted-audit` (`utils/assay/guard/engines/meta/admitted_audit.py`, the test `guard_admitted_audit`) makes sure that the list, the table and the matrix agree. Read the verdict of a name in the table. This guide does not copy the table.

### The plugin modes and the enforce rows

§V gives the two values of `CRUCIBLE_QUARANTINE_MODE`: `REPORT` and `ERROR`. `REPORT` is the default, and no preset sets a different value. Each build loads the quarantine plugin. In an `ERROR` build, each finding outside an opt-out region is a compile error.

To get the findings of a change, build the targets that compile the changed files, before and after the change. Then compare the output of `python3 utils/bin/guard sections OBJECT...` for their objects. Each object holds the findings of its unit in the section `.crucible.quarantine`, so a cache hit of ccache gives the findings too.

The `enforce` rows of the rule table give a directory a mode, `report` or `error`. A file that no `enforce` row holds has the mode `report`. In each build, a finding in a file with the mode `error` is a compile error. A row with the word `include` sets the mode of the three include kinds only: `layer-header`, `door-header` and `upward-include`. A row with no such word sets the mode of each kind. Such a scope can make the include rules of a base directory errors while its std headers wait for their families. The kind `replace-pending:HEADER` of an `allow` row with `until` is no include kind, so a row of the scope `include` does not make it an error.

The `language` row of the rule table holds `include/foundation/core/`, `src/foundation/core/` and `include/fixy/Core.h`, the files of the language. In each build and each mode, the plugin gives a compile error in such a file for each of these items:
- An include outside the allowance of the layer F0 primitives, an include that only an `allow` row with `until` gives, and a system header
- A declaration whose type holds a library type that no `admit` row admits there
- An expression, also an unevaluated operand, that names a library entity that no `admit` row admits there.

An `admit` row with `in` admits in a file of the language under one of its paths. A row with `until` admits there only with `in`. Each such use is a finding of its pending kind and no error. The restriction `consteval-only` admits only a class that holds a `std::meta::info`, and the members of such a class. The compiler permits such a class, such as the `std::vector` that a `std::meta` query returns, only in a constant evaluation. The head comment of the rule table gives the rules.

At this time, each `enforce` row of a quarantined directory has the mode `report`. A directory changes to `error` when it has no finding outside the opt-out ledger. The four base directories `include/foundation/`, `include/fixy/`, `src/foundation/` and `src/fixy/` have a row `error include`. A new include of a header outside the allowance of its layer in a base file is then a compile error in each build. A change of the mode of a file compiles again only the units with a finding in that file, and a change of a reason or of a comment compiles nothing. `loop stamps` (`utils/assay/loop/stamps.py`) writes the inputs that make this so.

### The ratchet (R11)

The finding count of each directory and each kind can only decrease. The plugin writes the findings of a translation unit into the section `.crucible.quarantine` of its object, and ccache keeps the findings with the object. The runner of the engine plugin (`utils/assay/guard/engines/plugin/runner.py`) reads the section of each object of the target `all` one time. The rule `quarantine` (`utils/assay/guard/engines/plugin/quarantine.py`, the test `guard_plugin`) counts each distinct finding one time. A finding of the kind `opted-out` counts with the reason of its region. Its region is the region of its file with the last first line at or before its line, because a region cannot open inside another region. `guard write --rule quarantine --admit` writes a count of the kind `opted-out` or `region` above its row, and no other count.

`utils/ledgers/quarantine.txt` holds the count of each directory and kind, and `guard write --rule quarantine` generates each of its rows. The directory of a file is its parent directory with `/` at its end, such as `include/fixy/os/`, and a file of the build directory has `@build/` or a directory under it (the key of `quarantine.py`). A row holds no entity and no line, so a change that only moves code in a directory keeps each row. A kind such as `replace-pending:std::bit_cast` holds a name, and that name is part of the key. The rows of the kinds `region` and `opted-out` keep the key `CLASS[tag]` of the region as their entity, because each region is a reviewed exception. The rule refuses two regions of one directory with one key, other than in the build directory, where a generator writes one region into many files. A count above its row fails the test, so a new finding cannot pass because a finding of a different kind or of a different directory went away. A directory that the ledger does not hold and that has a finding fails the test too, so a new directory has no finding. The owner accepts one loss: a change that replaces a finding with a different finding of the same kind in one directory passes. A count below its row passes, because a ledger fails only on a growth. A write from one build lowers no row, because one build cannot see the findings of a different build (the write of `utils/assay/core/ledger.py`). Only the reduce of the gate of `loop land` lowers a row (the reduce of `utils/assay/loop/gate.py`). `guard write` refuses a count above its row, and `guard write --rule quarantine --raise` is only for a change of the plugin or the rule table, or for a move of a finding to a key with no row. The write reads no git history, so a move of code to a different directory raises the count of that directory. Give the reason of such a raise in the commit.

The rules of the parse builds read the base of a change (the change of an arm of `utils/assay/loop/syntax.py`). The base of the change is the first item of this list that applies (`change_base()` of `utils/assay/core/git.py`):
- The commit that the environment variable `CRUCIBLE_CHANGE_BASE` names
- On a branch other than `main`, the merge base with `main`
- In a work tree with an edit that is not committed, or with a new file, `HEAD`
- Else the first parent of `HEAD`, also for a merge commit.

`guard list --build-dir DIR --path FILE|DIRECTORY|DIRECTORY/ --kind KIND` prints the findings and the regions, each with its file, its line and its entity. A path with `/` at its end selects the files of that one directory, the key of a row. A row gives no warning, so the list is the place where a person who removes findings sees them. A row `reason PREFIX | REASON` gives the reason of each count row of a path that the prefix holds, and the longest prefix decides (the reason of a prefix of `utils/assay/core/ledger.py`). Its reason names the step of the plan that removes the findings. The counts stay the same, and a reason row that holds no count row is an error. Each other ledger of the policy count reads the same rows. On a merge conflict in the ledger, take the version of main, build, and run `guard write` again.

The ledger holds one set of rows. Each row holds the largest count of its key over the configurations of the gate of `loop land`, and the set judges each build. A count above its row fails, a count below its row passes, and a new key fails. The configure presets with the tier `gate` of `CMakePresets.json` are the configurations (the configurations of `utils/assay/loop/gate.py`). The name of a configuration is the build kind of `utils/assay/core/target.py`, with `-bench`, `-fuzz` and `-syntax` for those options. The build kind ends with the x86-64 level of `CRUCIBLE_X86_LEVEL` when the preset sets it (`utils/assay/core/configuration.py`). These are the configurations:
- `x86_64-debug-asan` is the default preset on x86_64
- `x86_64-release` is the release preset
- `x86_64-release-v3` is the preset `release-v3`: the release preset with `-march=x86-64-v3` and `CRUCIBLE_X86_LEVEL` set to `v3`. It builds the AVX2 arms and runs each test at the width of 256 bits
- `x86_64-debug-tsan` is the tsan preset, which compiles the preprocessor arms of `__SANITIZE_THREAD__`
- `x86_64-debug-ubsan-strict` is the preset `ubsan-strict`
- `x86_64-debug-asan-bench-fuzz` is the preset `bench-fuzz`: the default preset with `CRUCIBLE_BENCH` and `CRUCIBLE_FUZZ` set to `ON`, which the CI job fuzz builds
- `x86_64-debug-asan-syntax` is the parse build of the preset `syntax-x86-64-v3`, with `-march=x86-64-v3`. It compiles the AVX2 arm of `include/crucible/SwissTable.h`, which no other configuration compiles on the build host
- `aarch64-debug-asan-syntax` is the parse build of the preset `syntax-aarch64`, with the cross compiler of the patched GCC for aarch64.

The reduce of the gate runs when the first round of a landing builds each configuration with no problem, for example a landing with `--all-configurations`. The reduce gives one `guard write` of each counted rule the build of each configuration that checks the rule. The write takes the largest count of each key over these builds, and it lowers each row above that count. It removes each row with a largest count of 0 (the reduce of `utils/assay/core/ledger.py`). A landing that builds only some configurations lowers no row.

A parse build compiles no object (the parse build of `utils/assay/loop/syntax.py`). Its cache variable `CRUCIBLE_SYNTAX_ONLY` adds `-syntax` to its name. `python3 utils/bin/loop syntax BUILD_DIR` parses each unit of the target `all` with `-fsyntax-only` and the plugin. The plugin writes one report file for each unit, and the runner of the engine plugin reads the reports in place of the sections. The driver removes a native flag, such as `-march=native`, from each compile when the compiler of the build refuses that flag. A parse compile and an object compile of one unit give the same findings. The plugin runs the walks of the end of the unit after the parse and before the middle end, which releases the parameters of some declarations (the hooks of the unit of `utils/tools/quarantine/plugin.cpp`). The plant `plant-parse-object` compiles one unit both ways.

`cmake/Toolchain-gcc16-aarch64.cmake` finds the cross compiler that `python3 utils/bin/setup gcc PREFIX --target aarch64-linux-gnu` builds (§I). The preset `syntax-aarch64` sets `CRUCIBLE_HAVE_BPF` to `OFF`, because `include/crucible/perf/bpf/vmlinux.h` holds the kernel types of x86_64. The plants `plant-syntax-configuration` and `control-syntax-configuration` of the plugin witness hold an arm that only the parse build for x86-64-v3 compiles.

An arm is a preprocessor conditional on a macro of an architecture or of an ISA extension, such as `__aarch64__`, `__AVX2__` or `__ARM_NEON`. A change makes each parse build necessary when a changed C++ file holds an arm in the working tree or at the base of the change. The change of an arm of `utils/assay/loop/syntax.py` gives the rule, and the parse tree of the file gives the conditions. A macro name in a comment or in a string is then no arm. The gate of `loop land` runs the parse configurations of such a change. The rule `parse-builds` (`utils/assay/guard/engines/buildsys/parse_builds.py`) judges each configured parse build, and it reads no change. Its test is `guard_parse_builds`, with the label `ci_guard`.

After its build, `loop test` runs `loop syntax` on each configured parse build, also for a change with no arm (§XV "Compile time", rule 14). The rule then parses nothing. It refuses a unit with no current report, and the rules `quarantine`, `heavy-include`, `syscalls`, `door-unit`, `narrowing-cast` and `owners` judge the reports. A parse build that is not configured gives no finding, and the rule does not apply when no parse build is configured. For a change of an arm, `loop test` prints the command `cmake --preset PRESET` of each parse build that is not configured. A run in a fresh copy of the tree first configures each parse build that `python3 utils/bin/loop syntax --changed --root ROOT` names.

The driver keeps the report of a unit whose compile command, enforce rows and dependencies did not change after its last parse (the kept reports of `utils/assay/loop/syntax.py`), and it parses only the other units. On 2026-10-11, the x86-64-v3 parse build parsed its 1019 units in 62.0 s at 16 jobs, and the aarch64 parse build its 954 units in 64.1 s. The next run kept each report and took 1.9 s. That time is too long for a test. For that reason, the parse runs in `loop test`, and the test only reads the reports. A change of an arm, also one that removes the arm, makes the gate run the parse configurations, and a change of a different file does not.

A change that moves a finding of an arm that only one configuration compiles to a key with no row writes the raise with `guard write --raise` in the build directory of that configuration. No build skips the test because of its configuration. The one set also judges a build of a configuration that the gate does not have, such as an aarch64 leg of CI. An arm that a configuration of the gate counts then passes, and each new finding of an arm that only such a build compiles fails. The rules `heavy-include` and `syscalls` judge a build in the same way. The test does not apply to a build whose compiles do not load the quarantine plugin. The vessel units that need PyTorch compile only when `TORCH_DIR` is set. Of the presets, only the preset `vessel` sets it, and its tier is `nightly`. The gate does not build it, so the ledger does not count those units (decision 5 of section 18.23 of the plan). A build with `TORCH_DIR` fails on their findings, so the test preset `vessel` does not run `guard_plugin` and `guard_artifacts`. No configuration turns on `CRUCIBLE_SENSE_HUB_V2`. So each build compiles the SenseHub v2 sources as two object libraries that no target links, one with `CRUCIBLE_SENSE_HUB_EXTENDED` and one without it, and the ledger counts each of their arms. The verify, bench and PGO presets are not configurations of the gate. On 2026-10-03, the verify preset compiled no finding above its count. Only the preset `bench` compiles the sweep `bench_fp_sweep`, and no ledger counts its findings, so the test preset `bench` does not run `guard_plugin` and `guard_artifacts`. The two tests judge each other bench in the build of the preset `bench-fuzz`. The PGO presets are the release or the bench preset with a profile, and their one arm of their own, on `CRUCIBLE_PGO_PROFILE` in `bench/bench_harness.h`, has the findings of its other arm. A preprocessor arm in a quarantined file that only such a build compiles is not counted. The step "Ledgers of the build kind" runs the check in each leg of the default and the release preset, and the job fuzz runs it too. A host with other ISA extensions, such as a CI runner, gives the name of the configuration of the build host. Its native compiles can select another arm, such as the AVX-512 arm of `include/crucible/SwissTable.h` on a host with AVX512BW. The one set judges it, so such an arm gives a count above its row there, which fails, or a count below its row, which passes. When the build host changes to such a processor, the reduce of the gate lowers each count below its row, and a count above its row needs `--raise`. A fixed `-march` for each configuration would give each host the same counts. The tree does not use one, because the release build, the benches and the flag matrix compile for the processor of the host.

The negative fixtures are not objects of `all`. The fixture driver keeps the quarantine plugin in the compile of each fixture, with the mode report (The quarantine plugin of `utils/assay/loop/fixture/store.py`). A fixture stops on its own error, and the plugin then gives each finding as a diagnostic "quarantine: KIND ENTITY" of the SARIF log. Six rules are exceptions, and each of their findings gives a compile error of its own. They are the contract rule (§XII), the rules `binding-hook`, `borrow-match`, `base-namespace` and `fresh-brand` of the plugin, and the rule `specialization-home` other than its record. The kinds `scope-static` and `scope-return` of the rule `brand-escape` are exceptions too. The driver renders the log for the regexes and the rule of the reason with no such diagnostic. Then no other finding of the plugin fails a fixture. The record of each run holds the findings of the plugin in the source of the fixture, its census. The rule `quarantine` counts these findings with the findings of the objects, in `utils/ledgers/quarantine.txt` and at the same grain (`utils/assay/guard/engines/plugin/fixtures.py`). The directory of the source of a fixture, such as `test/foundation/neg/`, is a directory of the ledger. The rule counts these kinds of the census:
- Each kind of the rule `quarantine`
- The kinds `detail-use`, `lifetime-start`, `unchecked-use` and `door-use`, because a fixture can use a private namespace of the base, a forged lifetime, an unchecked walk or a second door owner for its probe. Each row of these kinds gives its reason, which tells what the fixtures of the directory probe, and a row with no reason is an error. A new count of such a kind needs `guard write --rule quarantine --admit --reason TEXT`.

The rule does not count the kind `testing-use`, because test code can use the testing door. It does not count the kinds of the rules `mint`, `permission-storage`, `proof-routes` and `specialization-home`, or the kind `outside-home`, because a fixture with such a finding probes the rule of that kind. The plants `plant-fixture-probe-kind` and `control-fixture-uncounted-kinds` of the rule hold the two parts. A new directory of fixtures has no finding. The test `guard_plugin` waits for each fixture test (`test/CMakeLists.txt`).

The census names the source of a fixture relative to the argument `root=` of its compile command, so a check from a different checkout gives the keys of the build. A build with no fixture run, such as a parse build, gives the counts of its objects only, and a census is not necessary. In a build with a fixture run, a fixture with no record, with no census or with the census of a different stamp is an error. The reduce of the gate takes the rows of the fixtures from the builds of objects. It refuses its builds when no build of objects has a fixture run, because such a reduce removes each row of a fixture.

The census of a fixture holds the findings of its source only. A file that only the compiles of fixtures read then has findings that no ledger counts. The rule `quarantine` reads the files of each unit of the census, and it refuses each file of the tree or of the build directory that a fixture compile reads and no object of `all` reads. The source of each fixture, and the fact files and the mode stamps of the plugin, are no such file. Give such a file a compile in `all`, as `test/layer` gives each header of `include/`. The plants `plant-fixture-only-file` and `control-fixture-files-of-all` hold the check. On 2026-11-11, `guard check --rule quarantine` on the default build took 6.4 s with the census of the fixtures, against 3.3 s for the objects alone (median of three runs).

On 2026-10-09, the census held 1620 findings of 771 of the 2159 fixtures, and each fixture passed with the plugin in its compile. 324 of these findings are of the four kinds of a probe. On 2026-11-11, the ledger counted the 1577 findings of the census of the default build in 63 rows of the directories of the fixtures, and 6 of these rows are of a kind of a probe. 2155 of the 2159 fixtures stop on an error that is not a warning that `-Werror` changes to an error, and the plugin does its walks of the end of the unit after that error too. With the plugin, the compiles of the fixtures ran 9072.5 G user instructions, against 8688.6 G with no plugin. A census in a separate compile costs as much as the compile of the fixture: 8.9 T against 8.7 T. The census then uses the compile of the fixture. A fixture that compiles fails its test, and its census comes from the section of its object. The result store of the driver then keeps no such compile. A unit with no report gives a note for each region at the use of its begin macro, and for each opted-out finding, also in a file of the enforce mode error. An opted-out finding of the census then counts with the reason of its region, as an opted-out finding of an object does.

### Hot path and compile time (R12 to R17)

A family operation on the hot path compiles to the same instructions as the code that it replaces (R12). The rule `codegen-shapes` (`utils/assay/guard/engines/elf/codegen_shapes.py`, the test `guard_codegen_shapes`) holds R12 for each pair of `test/shape/core_shapes.cpp`: a family operation, and the raw code that it replaces in an `ORACLE` opt-out region. The two functions of a pair compile in one unit with the flags of the foundation library of the build. Each build type then compares them with its own level, hardening flags and contract semantic, for each of the fixed targets `x86-64`, `x86-64-v3` and `x86-64-v4`. The rule removes the target words of the build, such as `-march=native`, so each host gives the same verdict. The compile of the verdict has no sanitizer flag, because a sanitizer adds a test to each memory access. In a build with a sanitizer, the run also prints the counts of each pair with the sanitizer for the first target.

The rule reads the instructions on the paths that return, and it normalizes them: a register becomes its class and its width, a jump becomes its kind of target, and a relocation becomes its symbol. Then it finds the instructions that only the family side has. It refuses each such instruction that is a check, a branch or a call, unless the pair declares that difference. It always refuses a division and a load with an index register. It refuses each such instruction in a loop, unless the pair declares a branch. A loop is the instructions on a path from the target of a backward jump back to that jump. In a unit with the hardening flags, a declared check or branch can have the second test that the hardening puts on each of its two edges. The two sides must hold the same locked instructions. A pair that declares no check, branch or call must give the family side no more instructions than the raw side. The declaration `longer=N` adds N to that limit, and it permits no check, branch, call or instruction in a loop.

A declared difference is a cost on the hot path. When the family side of such a pair is longer, each run gives a plain line with the counts of the pair, and the line fails nothing. A run with `--warnings-dir` writes these lines to `<build>/check-warnings/codegen-shapes.numbers`, and `guard warnings` prints them after the tests (§XV "The budgets of the tree"). In the Release build of 2026-11-11, those pairs were `box_get` (at this time `box_read`), `option_expect`, `option_expect_niche`, `switch_unreachable` and `view_append` at each target, and `view_sum` at `x86-64-v3` and `x86-64-v4`.

The command `python3 utils/bin/guard asm-compare` (`utils/assay/guard/asm_compare.py`) compares the code of each function of a list in two objects, two builds, or a git revision and the tree. It prints the instructions that only one side holds, and it normalizes them as the rule `codegen-shapes` does.

The rule also refuses a branch, a call, a division and an indexed load in the compiled primitives of `fixy::ct`. The proof of a safe access comes from a type, such as an index type, a fixed extent or a memory order in the operation name. It does not come from a branch at each access. Rules 1 to 5 of §XV "Compile time" are R13 to R17.

### Static TLS (R19)

The base holds only small thread-local data. A shared library with a variable of the initial-exec model needs its full TLS block in the static TLS of the process. `dlopen` finds that block only in the surplus that glibc keeps. With the default tunables, glibc 2.43 keeps 1664 bytes of that surplus free in a new process (measured on 2026-10-12). The flag of `src/foundation/ContractHandler.cpp` has the initial-exec model, so each library that links foundation must have a small TLS block.

The rule `static-tls` (`utils/assay/guard/engines/elf/static_tls.py`, the test `guard_static_tls`) holds R19. It reads each member of each static library of the root, and it adds the bytes of the base thread-local variables of the member. A base variable is each variable of a member of `libfoundation.a` or `libfixy.a`, and each variable with a name in the scope `foundation` or `fixy` in a different member.

The rule also reads each shared library and each module of `all`. The TLS block of a library goes into the static TLS when the library has the bit `DF_STATIC_TLS` or an initial-exec relocation. It also goes there when a different library has an initial-exec relocation of a variable that the library defines. The value of such a library is `p_memsz` of its segment `PT_TLS`, rounded up to the alignment of the segment. The item of a library is its path in the build directory. The rule reads no program, because the static TLS of a program and of its needed libraries takes no part of the free surplus.

An item over the limit of the rule fails the test, unless a row of the ledger of the rule keeps it. A row has no build kind, and it judges its item in each build. No member is over the limit. The one row keeps the plant library of the run-time witness. A hot path takes its context as a parameter and reads no TLS.

The last case of `test_process_wide_across_libraries` is the run-time witness of the rule. After the writer and the reader, it loads two libraries that `test/static_tls_block.cpp` makes. The initial-exec block of the control holds the limit of the rule, and the control must load. The block of the plant is 64 times that size, and `dlopen` must refuse it. The test clears `GLIBC_TUNABLES`, so a tunable cannot change the result.

---

Zero copy. Zero alloc on hot path. Every instruction justified.
L1d = 48 KB. L2 = 2 MB. Squat upfront, point into it, write into it.

If variance > 5% in benches, ignore results. The laptop is throttling.

If a rule here conflicts with reality, measure, fix reality, or fix the rule.
Never write code that contradicts both.

Permissions prove what's safe. The cost model decides what's profitable.
Neither alone is enough. Both together is the whole game.
