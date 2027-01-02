# Foresight of memory

Crucible knows much about the memory that a program needs next. Types state sizes, channels state capacities, a store counts an image before it writes it, and the recorder knows each tensor of an iteration. This design joins these facts for the whole of Crucible. The peak of the memory becomes as low as the program allows, and a block costs no page fault and no system call.

The design uses the terms of `misc/LIFETIME.md`: life, region, owner, place, marked end, and the closed list of the facts of the run.

Each claim has a mark:

| Mark | Meaning |
|---|---|
| M | Measured for this design, at commit c5f5716ade |
| C | Read in the code of that commit |
| K | Calculated |
| H | Measured in other work on the recorder, the store or the allocator |

## Result

1. The best foresight is a place and not a page. A block that gets the place of a plan needs no fault, no call and no guess.
2. The sizes of the tensors for an input that nobody saw are known exactly. In seven of eight programs of real size, 100 % of the blocks are known after 2 to 4 sizes, with 0 wrong bytes (M). The eighth program takes its sizes from the data. One region costs 2 to 11 us to learn and 0.3 to 1.2 us to evaluate (M).
3. The packing of a plan for a new size costs 21 us to 1.4 ms for 230 to 4,423 ops. Its pool is at most 9.6 % above the least one (M).
4. A replay pays for a pool that nobody reads. Each activation after the first one clears it. A pool of 700 MiB costs 14.6 ms when somebody wrote it. It costs 634 ms and 700 MiB of memory when nobody wrote it (M). With no block and no fill, an activation takes 37 to 62 us (M).
5. PyTorch in a pool of its own plan is 13 to 30 % faster than with glibc. It has the lowest peak of all allocators in the two training programs (M). The time comes from pages that stay, and a good heap gives it too. The low peak comes from the plan.
6. A plan of one iteration stands 0 to 2.2 % above the floor of the live bytes (K). The first 2 to 4 iterations have the peak of the heap.
7. The types alone know 8,576 bytes of the blocks of a Vigil (M). The counts of the mints know the rest. So the build can prove the largest memory of a pipeline only from the counts that each part states.
8. One mechanism serves all sources: a demand with its bytes and its ground, one ledger with one limit, and the three verbs admit, place and settle.
9. Many ideas give no gain and stay out (see "Left out"). A fill of pages ahead pays only for the log of the recorder.
10. The work has steps, and each one is useful alone.

## Terms

| Term | Meaning |
|---|---|
| Demand | A count of bytes that a source takes next |
| Ground | The reason to believe a demand: a guess, a formula, a plan or a type |
| Plan | The offset, the size and the life of each block of one iteration |
| Form | The formula of one number in the dimensions of the input |
| Row of ops | The ops of one forward in their order, without their sizes |
| Row of takes | The blocks that one thread takes in one iteration, in their order |
| Pool | One block that a plan cuts into places |
| Mark | One bit for each 4 KiB of a pool, which tells that a live block has it |
| Ledger | The one object of the process that adds the demands under one limit |
| Heap | The allocator of the base, which serves each block with no plan |
| Floor | The most live bytes at one time. No allocator can hold less |

## Rules

1. **A prediction never changes a result.** A wrong form, a wrong plan or a full pool sends the block to the heap. Two live blocks never share a byte.
2. **A prediction never changes an address through a clock.** The offset of a block is a function of its plan. The base of a pool is a take of the heap. This is rule 5 of the facts of the run.
3. **Memory stays below one limit.** A pool grows only when the ledger admits it.
4. **The thread of the program waits for nobody.** It makes no system call to get a place, and it takes no lock.
5. **A source that says nothing costs nothing.** It has no row in the ledger, and it behaves as it does without this design.
6. **Each fact has one home.** The heap sees demands and never the recorder. A second count of the same bytes is a defect.
7. **No row gets worse.** Each step shows one table beside main: p50, p99, the longest, the peak, the memory at rest, the page faults and the kernel time.

## Whole picture

```
known at compile time             known at the mint                     known one round ahead
types: Storage facts              HeapArray, file of the store          recorder: row of ops and input sizes
capacities of channels            pool of a plan, arena of a region     row of the takes of PyTorch
budget of an EpochArena           workers of a pool, limit of a cgroup  last use of an arena
      \                                  |                                   /
       \            Demand { bytes } on a ground: guess < formula < plan < type
        \                                |                                 /
         +-------------------  DemandLedger, one for the process  --------+
                               one limit, one row for each source
                               admit    before the take: does it fit, or less, or a refusal at the start
                               place    a block gets its place in a pool, when each byte of it is free
                               settle   the round of a source ended: the pages past its next demand go back
                                         |
     pool of a Vigil   CPU tensors of PyTorch   arenas of the stages   log and ring   pipeline at its start   store
```

| Layer | What it holds |
|---|---|
| `foundation` | `Demand`, the ledger, the pool with its live marks, the fold over the types. It knows no recorder, no session and no PyTorch |
| `fixy` | The ground as a band (`fixy/Bands.h`), the doors that each ground opens, the limit (`fixy/os/Cgroup.h`), the fold over a net |
| `crucible` | The forms of the sizes, the plans, and the statements of the recorder |
| `vessel` | The allocator that c10 calls |

## Sources

"Gain" is what a reader of the knowledge wins. "Zero" is a result too: the source knows it, and nobody would do anything else.

| Source, file and type | What it knows | When | Ground | Gain |
|---|---|---|---|---|
| `OneObject`, `ConstantCount` of `foundation/core/Storage.h` | The bytes of the block | Compile time | Type | Zero alone. A term of the largest memory |
| `BoundedCount`, `SharedRuns`, and the doors that write a block whole (`mint_heap_array`, `mint_heap_array_copy`, `mint_heap_array_written`) | The bytes of a row, the count, and that each byte is written now | The mint | Plan | 27 to 34 % of the first write of a block from 2 MiB on, by one populate (H) |
| `SmallList`, `GrowText` | The largest size | The mint | Plan | No copy and no second block with growth in place |
| The last size at a call site | A guess of the size | The run | Guess | Left out. The base has no capacity guess |
| `EpochArena` (`foundation/alloc/EpochArena.h`) | Its budget, and its last use | Compile time, end of an epoch | Type, guess | 10 of 62.7 MiB at rest (H). The retained limit is a constant of 64 MiB for each arena (C) |
| `BumpArena` of a region | The exact bytes (`run_bytes`, C) | The build | Plan | About 100 us for 1,000 ops, on a stage (H) |
| `HeapScope` | Small blocks of one thread | None | None | Zero. A bin serves them with no call |
| `channel_capacity` (`fixy/concurrent/HandleTraits.h`) | Places times bytes | Compile time | Type | Zero in the run. A term of the largest memory |
| `Box` payloads that go round between two threads | The next block is the one that ended | The pop | Plan | The place itself comes back, so no ledger is necessary. Chunks that go round take a third of the memory at the same time (H) |
| `TraceRing`, `MetaLog` | Pace and delay | The run | Plan | A burst of 56 ns for each op with the fill ahead, 71 ns without (H) |
| `StageNet`, `Pipeline`, `foundation/algebra/net/Priority.h` | Which stage is next, and the largest count of messages | Compile time | Type | Zero in the run: a stage takes small blocks and one arena that it owns. The gain is the bound: a pipeline that does not fit refuses at its start |
| `message_bounds_v` (`fixy/session/Turns.h`) | The next message and its type | Compile time | Type | Zero. The channel has its places since the mint, and a message is a value or a `Box` |
| `WorkerPool`, `WorkerPlan` | The workers and their nodes | The mint | Plan | Zero. The threads start one time. A start costs the walk of 2.25 MiB (`kThreadStartBytes`, C) |
| `WorkBudget` of a loop, the split of its grains | Which worker writes a part | The call | Plan | Zero at 64 workers and at 128 MiB, 11 % at 8 workers and 32 MiB (M). Left out |
| Region with its `MemoryPlan` | Bytes, place and life of each tensor | After two rounds | Plan | The table "PyTorch behind each allocator" |
| Forms of a row of ops | The same for a new size | The entry of the forward | Formula | The pool of a new size at its first call. Later, no two equal calls for a region |
| Row of the sections, such as train and test | The next region | One section ahead | Guess | Zero (see "Row of the sections") |
| Cipher, before a write | The exact bytes of an image | Before the take | Plan | One take in place of a growth |
| Cipher, before a load | The size of its file | Before the read | Plan | Not measured |
| `read_memory_headroom` (`fixy/os/Cgroup.h`) | The limit | The start | Plan | The limit of the ledger |
| Nodes, huge pages | The policy | The start | Plan | The policy of a range, set one time |
| Idle or busy, the senses | Nothing about bytes | None | None | Zero. The purger has its own periods |

### Compile time and run

| When | What is decided |
|---|---|
| Compile time | Bytes of a content, places of a channel, budget of an arena, the class of a part, the order of the stages, the bound of the pipeline |
| Mint | Counts and the limit |
| Run | Input sizes, the last use of an arena, whether the bytes of a place are free |

A new type gets its term by its owners, through their Storage facts. A new channel gets its term by `channel_capacity` and its cell. Neither needs a line of code. The contents of one channel can also share one limit on their rows. Each content then names the limit, and `bound_part` counts the rows of all contents one time (the shared limit of `include/foundation/alloc/Demand.h`). The works between the detect stage and the build stage do that with `WorkRowLimit`, and the regions in front of the publish stage with `RegionRowLimit`. The caller gives the type of the object that counts the rows, and without it the part has no bound.

## One mechanism

### Vocabulary

`Demand { ByteCount bytes }` stands in `include/foundation/alloc/Demand.h`. A node joins it when a second node counts.

The ground is a band of `fixy/Bands.h` over a chain in `include/foundation/algebra/lattices/ForesightLattice.h`: Guess < Formula < Plan < Type. Its orientation is `ClaimOrientation::stronger_is_higher`, as `PageBackingLattice` has it. The ground is one Graded value and not four types. `relax` and `satisfies_v` exist, the band has the size of its value, and each door names one least ground.

The life of a demand is the round of its source. It holds until the source states the next one, and no clock is in it.

| Ground | Who makes it | What it opens |
|---|---|---|
| Guess | Anybody, with no key: the last round | `settle`: how many pages stay past the round |
| Formula | `SizeForms::plan_at`, with `ForesightKeyGrant<SizeFormsGrant>` | Also a place whose live marks are clear |
| Plan | The packer of a recorded region, or a mint with a count | Also `admit`, and a place inside of a plan with no look at the marks |
| Type | The fold over the types | Also the static bound of a pipeline |

A ground moves only down (`relax`). None opens an address: the base of a pool is a take like each other one.

### Sketch of the types

The project compiler builds this sketch, and its assertions hold (M):

```cpp
// A place with no look at the marks: only a recorded plan opens this door.
template <class Band>
    requires IsBandOf<ForesightLattice, Band> && satisfies_v<Band, ForesightTag_v::Plan>
Option<uint64_t> place_of(Band const& plan, SlotId slot) noexcept;

// The one maker of a Formula.
class SizeForms {
    static foresight::Formula<SizedPlan> plan_at(DagRef<MemoryPlan const> packed) noexcept;
};

// Reflection over the members, the bases and the states of the owners.
template <class T>
consteval std::size_t constant_demand_of() noexcept;

struct Part {
    Box<Inner> one;                          // Inner has 800 bytes
    FixedHeapArray<uint32_t, 1000> many;
    HeapArray<int> counted;                  // a count of the run gives no constant
    int plain = 0;
};
static_assert(constant_demand_of<Part>() == 800 + 4000);  // Part states nothing

// The word of one source: one writer, one release store, and nobody waits.
class DemandRow final : Pinned<DemandRow> {
public:
    void state(Demand demand) noexcept;
    Demand read() const noexcept;
private:
    alignas(64) Atomic<std::size_t> bytes_{0};
};
```

Four wrong uses do not compile, each for its own reason (M):

| Wrong use | What the compiler says |
|---|---|
| A fill on a guess | Constraints not satisfied: `satisfies_v<..., Formula>` |
| A place with no look at the marks from a formula | Constraints not satisfied: `satisfies_v<..., Plan>` |
| A plan that is made with no key | The deleted `mint_band`: "a gate reads the tier of this band as evidence ..." |
| A guess that becomes a formula | No matching `relax` |

The band adds a key class and one arm to `band_key_t` of `fixy/Bands.h`. It also adds home and witness rows to `utils/rule-table.txt`, as each keyed band has them. That is no new rule. The fold needs complete classes, so a check file asks it: `Vigil.h` alone only declares `Cipher` and `DeadlineWatchdog`.

### Ledger

The ledger stands in `include/foundation/alloc/DemandLedger.h`. It is one object of the process: a `Budget<unit::Byte>` (`foundation/core/Budget.h`) with the limit, and 64 rows of one cache line. A source claims a row at its mint and is its one writer. With no free row, a source has no row and behaves as without the ledger.

- `admit(demand)` spends the bytes, or gives the bytes that are left. Then the caller lowers its limit or refuses. Only parts from 2 MiB on ask, at a mint or before a pool grows, and never for each block.
- `settle(demand)` is one release store of the bytes that the next round needs. The source gives back its own pages past them in the same step.

The limit comes from `read_memory_headroom` at the start, less a margin of 1/16. With no limit in the cgroup, it is the memory of the host.

Two sources share the limit in this way:

- **In sequence.** The first one settles before the second one asks. The net knows the order, so the door of the second one takes the proof `Settled<First>`, in the form of `OutboxFlushed`. Then the most is the larger demand and not the sum.
- **In parallel.** The sum has to fit at the mint. If it does not, the parts with a limit of their own go down first (the log and the arenas). Then the mint refuses.

A pool that grows for a new size asks before it grows. A refusal there gives no pool, and the blocks come from the heap.

**One count.** Each byte counts one time. `HeldMemory` (`foundation/alloc/HeldMemory.h`) counts each chunk and each span of a class from its map until its return to the kernel, in use or free (C). So the block of a pool stands in that count already. The log, the ring and the epoch arenas reserve their own pages, so they do not stand in it (C). The owner of the bytes tells which case a row has:

| Bytes of a row | In `HeldMemory` | What the row adds |
|---|---|---|
| Own pages: the log, the ring, an epoch arena | No | All its admitted bytes |
| A block of the heap past the largest class of a span (1 GiB) | No | All its admitted bytes |
| A block of the heap up to that size, such as the pool of a region | Yes, from its map on | The admitted bytes that it has not taken yet |

The used memory is `held()` and what the rows add. `held()` is an upper estimate, because a fresh chunk counts whole before its first write. So the ledger can refuse too early, but not too late.

One function reads the limit of the cgroup for the ledger, for the heap and for the broker of huge pages.

## Learner of the sizes

### Why it does not read regions

A program whose sizes never repeat gives no region at all (C). `end_forward` of `IterationDetector.h` reports a forward only when its keys equal those of a held one, and a key mixes the schema with `shape_hash`. So a learner that reads regions sees nothing of such a program. It has its own way in:

1. The detect stage (`src/BackgroundThread.cpp`) folds a second print over a row of ops. It is `combine_ids` over the schema hash and the depth of each op alone.
2. A whole row that is not repeated, but whose print the learner holds, goes on as a work of the new kind `SizesOnly`.
3. The first repeat of a print builds its trace one time, for the lives of the slots. It is no region, and no replay sees it.

The marks of the front end cut the rows, and the detector already holds them:

| Program | Start of a row | End of a row |
|---|---|---|
| Forward with no gradients | The entry of the forward | The exit of the forward |
| Training iteration | The first op after the step of an optimizer | The next such op |
| Training with no known step | The entry of the forward | The next entry of the same model |

A forward with gradients has no exit, because its iteration goes on through the backward (C). So a print from an entry to an exit would never see a training iteration.

### Where it lives and what it reads

The learner stands in `include/crucible/SizeForms.h` and `src/SizeForms.cpp`. It is a member of the state of the build stage (`BuildStage`), so one thread uses it. It reads the records of the ops in the order of op and port, out of the log or out of `TraceEntry::output_metas`. It reads dimensions only.

### Input columns

A column is one dimension of a tensor argument of the forward. The learner and the evaluation must give each column the same meaning, so both read the arguments and not the record. A record names an external tensor by its storage, and it does not tell which argument that is.

- **Who gives them.** The front end gives the dimensions at the entry of a forward that it records, in the order of the call. A row has at most 32 numbers. `mark_forward` takes a handle and one word (C), so its entry gets the numbers as one more argument.
- **How they travel.** They go with the entry and not with the exit, because a training iteration has no exit. The mark of an entry is two words, and the queue has 64 slots (`MarkSlotWords`, C). The numbers stand in a second array beside it, with a count and 32 numbers for each slot. That is 16.5 KiB (K).
- **How they are read.** The detect stage reads the numbers together with their mark. The count of the marks already tells when a newer mark replaced a slot. Such an iteration teaches nothing.
- **Training.** A training iteration has the arguments of its first forward.
- **C entries.** They give no arguments. Their rows have no columns, so they only repeat.
- **Other calls.** The count and the ranks of the arguments go into the print of the row. So a call with one more argument is another row.
- **Limits.** Equal columns count one time. At most 4 columns can move. With a fifth one, the row has no forms. A row with more than 32 numbers has none too.
- **Numbers that are no dimension.** A length that comes as a plain number is no column. A size that depends on it alone finds no form, and the heap serves it.

### Classes

A number is one dimension of one output. Each number has a site: the op, the kind of the number, the port and the axis. The dimensions of the outputs are the first kind. The dimensions of the inputs, the strides and the whole-number arguments come later, when the guard uses the forms. So the table keeps its form.

Two numbers are of one class while they were equal at each size seen. The first forward puts equal numbers into one class. Each new size splits a class where its numbers differ. So one region costs one compare for each number, and the forms belong to 8 to 17 classes in place of thousands of slots (M). A slot keeps the index of its shape class in 16 bits.

### Forms

For each class, the form is the first one of this list that fits each kept size, in checked whole numbers of 64 bits:

1. `c`
2. `a * x_i`
3. `a * x_i * x_j`
4. `x_i + c`
5. `a * x_i + c`
6. `(x_i + 2^k - 1) >> k` and `x_i >> k`, for k of 1 to 6

These rules apply:

- The kept sizes are the first one and the 7 newest ones.
- A form counts after one size that it did not come from. The form `a * x_i + c` needs two such sizes.
- When a column moves for the first time, no form counts, because nothing seen tells its part.
- An input size that was seen gives the seen numbers, on the ground Plan.
- The bytes of a tensor are its element size times its dimensions, in a checked product. In each program each output was dense (M). A slot whose recorded bytes are not that product has a constant or no form.
- A wrong number at a new size refutes a form. The class looks for the next form at most 6 times, and then it has none for good. A wrong form costs a block of the heap and nothing else.
- Sizes from the data and rows with more than 4 columns have no form. Such blocks come from the heap.
- Control flow by size gives another row of ops with another print, so it gets forms of its own.

### Bounds

The learner keeps 8 rows of ops, and the oldest one goes. A row has at most 65,536 slots, 1,024 classes of numbers and 4,096 classes of shapes. A row past a bound has no forms. A slot takes 2 bytes for its class and 8 bytes for its life. A training of GPT-2 takes 20 KiB. The worst case of all rows is about 7 MiB (K).

### Oracle and counts

A test build evaluates each region before it learns it, and compares. The product counts the known, the wrong and the unknown slots.

### Forms in the store

A saved session can hold its forms. Then a program that starts again knows its sizes at its first call, and not after 2 to 4 sizes. It is also the one way to bring the peak of the first iterations down to the peak of the pool: 2,912 to 2,749 MiB and 5,785 to 5,685 MiB (K).

The forms and the row of the takes are an object of their own in the Cipher, under the print of the row of ops. No region changes its format. A form out of a file is data from outside. The load checks each index and each bound, and the form opens only what a formula opens.

## New size

At the entry of a forward with a new size, the thread of the program does two steps:

1. It evaluates the classes, in 0.3 to 1.2 us.
2. It calls `RegionPacker::run_slots` over the lives of the row with the new bytes.

Rows up to 4,096 slots pack there, one time for each size (1.4 ms at 2,037 slots). The last 8 sizes of a row keep their plans. A larger row asks the build stage, and its first forward at that size runs from the heap. A plan has to stand before the first take of the first op.

The forms go to the thread of the program as an immutable table in a `Box`. They go through a slot of one place, where the newest table wins (`foundation/core/HandoffSlot.h`). `pending_region_` goes the same way.

### Replay of a new size at its first call

**With no Python, no.** `run_replay` skips the Python code. Code such as `if length > 128` runs other ops with no sign of it. The rule `UNPROVEN` of `vessel/torch/replay_api.h` stays: a plan answers only for an input that a followed forward proved.

**With Python and the guard, yes.** The numbers of an op are classes too: its dimensions, its strides and its whole-number arguments. So `compute_shape_hash` gives the hash of each op, and the guard compares it with the live op. A wrong form gives another hash, and the forward goes on as a record. The result stays right in each case, because the ATen kernels compute on the live tensors, and the plan gives only places.

The gain: a new size needs one followed call in place of two recorded ones and a build.

## Pages and addresses

| Action | Rule |
|---|---|
| Keep | A pool keeps its pages while it lives, so the second iteration has no fault |
| Return | A page of the pool with no live mark for two generations of the purger goes back. That is the rule of the free spans, and the purger reads the marks. A source that settles gives its pages back at once |
| Fill | None for a pool. The first iteration in a pool faults each page one time, as the heap does. Only the log fills ahead |
| Claim | The purger takes the marks of a run of 2 MiB before the call, with one atomic step for each word. It gives them back after the call. A take that finds a mark goes to the heap |

So no take waits, and no page goes away below a live block.

**Addresses.** The offset of a block is a function of the plan. The base of the pool is a take of the heap. No answer of the kernel, no clock and no page state goes into one of them. The purger changes only which pages have a frame.

One limit is real. A block goes to the heap when its place is marked. The purger can decide that, and also the end of a tensor on another thread. So such an address depends on time. The purger marks only a run that was free for two generations, but it can still meet a take.

To keep rule 5 of the facts of the run in full, the purger takes marks only between two iterations. The cursor of the takes stands then. So only a program that ends tensors on another thread has such addresses, and the C library gives it the same. No value and no hash reads an address.

**Bound.** The resident memory is at most the live blocks outside of the pools and the sum of the pools. A pool is at most its load times 1.10 (the worst one was 1.096, M). The pools are at most what the ledger admitted. In five programs, the pools and the heap together stand 0 to 2.2 % above the most live bytes (see "Plan of one iteration"). Before the plan, the heap has the bound.

- The largest size of a row makes the pool. A smaller size uses the front of it, and the rest goes back after two generations.
- One pool serves one Vigil at a time. The next row starts in it through the marked end of a region, so two pools never stand side by side.

### Row of the sections

`mark_forward_entry` already names the model, so the region of a forward is known at its start. A predictor of the row of the sections would know it one section earlier. Only a fill could use that time, and a pool needs none. The pages of a longer pool go back by the rule of the two generations. So this predictor stays out.

## First users in Crucible

### Pool of a region

`CrucibleContext::activate` and `switch_region` call `PoolAllocator::init`, which takes zeroed bytes. No product code writes or reads them: the ATen kernels of the replay take their own blocks. Only `crucible_op_addresses` (`vessel_api.cpp`) and the tests ask for an address (C). A region that comes back gets a span with old bytes, and `zeroed()` writes the whole pool. Two models in turns pay that at each forward, because `take_region_of_model_` (`src/VigilForwards.cpp`) deactivates the one and activates the other.

So the pool has two states, and a type names each one:

| State | What stands | Which doors take it |
|---|---|---|
| Planned | The columns: the device of each slot and the registered external slots | Reads of devices and of external slots |
| Backed | The block too, with the address and the bytes of each pooled slot | Each read of an address, each write of an output |

- An activation makes a planned pool. It takes no block, and it writes no byte.
- `back_pool()` of the context is the one door to the backed state. It stands on a mutable name of the context, takes the block one time, and gives the proof that each address door asks for. So no read allocates in secret.
- A kernel gets the proof one time for a region, so no op pays a check.
- `Vigil::resolve_slot_address` and `crucible_op_addresses` back the pool at their first call. When the host refuses the block, they give a refusal, the pool stays planned, and the replay goes on.
- A hidden take inside of the first read of an address would need less code. But a read would then allocate, and each read would have an arm for it. So the type states the difference.
- A switch with a planned pool copies no byte, and it cannot refuse with `lost_slot`, because no slot holds bytes. A switch that refused before then goes on.

The gain: an activation takes 37 to 62 us in place of 14.6 ms or 634 ms, and it adds 0 in place of 700 MiB (M).

**Pool with no fill, later.** The block of a backed pool can come from the unwritten door (`UnwrittenBytes` of `foundation/AlignedBytes.h`). A function `has_unproven_slot(region)` in `src/CrucibleContext.cpp` walks the ops of depth zero. An op that is no maker writes each output whole, and the slot of a maker needs a whole write as its first use. A maker is an op that gives bytes with no value: `empty`, `empty_like`, `new_empty`, `empty_strided` or `resize_`. The function finds these ops, and the ops that write whole, by their schema hash. A region with an unproven slot gets the fill. The kernels of Crucible get their outputs through `with_output_views`, so each kernel states that it writes them whole. The walk is linear in the ops, and it runs only when a pool takes its block. This step waits for the kernels, because nobody writes the pool before.

### Log of the recorder

Its own keeper fills it. It gets a row in the ledger with its budget, and it settles at rest. It has no other change.

### Arenas of the build and publish stages

Each arena keeps up to 64 MiB for good (`default_retained_bytes_limit`, `PipelineLimits::scratch_retained`, C). With this design, a stage that finds no work for one period of the purger calls `set_retained_limit(0)` and opens an empty epoch. That is `settle(0)`. A stage with work keeps the use of its last epoch. The gain is 10 of 62.7 MiB at rest after iterations of 20,000 ops (H).

## Tensors of PyTorch

PyTorch has an official hook for its CPU memory, `c10::SetCPUAllocator`. Crucible uses it behind a switch of the session. The switch is off by default until the numbers hold. Crucible never replaces `malloc`, and it changes no memory of a device.

### What c10 asks for

The headers are `c10/core/CPUAllocator.h`, `c10/core/Allocator.h` and `alignment.h` of PyTorch 2.16.

- **Life.** `SetCPUAllocator(alloc, priority)` runs one time at the start. The object lives as long as the process, because each block keeps its deleter.
- **Deleter.** `raw_deleter()` must give the deleter, and the context of a block must be its address. oneDNN calls `raw_deallocate`, and a probe with a context of its own ended the process there (M). So the deleter gets the address alone. It compares it with the range of the pool, and then it reads the marks.
- **Alignment.** 64 bytes (`gAlignment`). The pool has 4 KiB. A request of 0 bytes gives a null address.
- **Fill.** None. `zeros()` writes itself. `resize_` takes a new block, copies and ends the old one, so it needs nothing.
- **Refusal.** A take that the host refuses gives the error of PyTorch, as its own allocator does. The process goes on.
- **Profiler.** The allocator of PyTorch reports each take and each give to `c10::profiledCPUMemoryReporter()`. This allocator does the same while the profiler records memory. Else the memory view of the profiler would be empty.
- **Return of memory.** The purger of the pipeline gives free pages back while a session lives. After the last session, the memory helper does it slowly while the program works, and `CRUCIBLE_MEMORY_HELPER=1` does it at once.

### First step: blocks of the heap

The heap of the base gives the time already, and its peak is the highest one in both training programs (M). So this step comes after the new range of large blocks, and it lands only with a peak below the one of glibc. It needs no form and no plan.

Three facts of the heap need a measurement before the switch becomes the default:

- **Node.** A large block prefers the node of the thread that takes it (`MPOL_PREFERRED_MANY`, C). PyTorch lets the threads of a loop touch the pages first. On the virtual machine, a loop over both nodes ran as fast with all pages on one node (M). A host with two sockets is not measured, and there the policy of the first touch can be better.
- **Start of a block.** Blocks whose starts have equal low bits push each other out of the first cache of some processors. An elementwise op reads two or three blocks side by side. So the starts of large blocks have to differ, as the places of the spans do.
- **Threads.** Each thread that takes a tensor gets a heap of its own. The threads of the loops of PyTorch can be many.

### Second step: planned places

**The source is the row of the takes**, and not the slots of the recorder. In a convolution network, 51 to 58 % of the bytes stand inside of ops (M), where no recorder sees them. The allocator notes for each take of the session thread its position since the entry, its bytes and its end. After two equal rows the lives are known, and the packer of the memory plan gives each take a place. The plan holds the real ends, from the deleter, so it needs no life from the graph.

For a new size, the bytes of a take are a constant part of an output or an input of its op. The forms give the dimensions of that op.

**Place in the pool**, in `include/foundation/alloc/PlacePool.h`: one bit for each 4 KiB of the pool, in atomic words. The planner uses 4 KiB as its alignment for this pool. A take has three steps:

1. The cursor of the thread goes one on, and the bytes are compared with the bytes of the plan at that position.
2. The marks of the place are read. Each bit has to be clear.
3. The marks are set, and the address is the base plus the offset.

The deleter clears the marks with release, on any thread, and a take reads them with acquire. A probe with a list of the earlier blocks of each place had 104 entries for each block of ResNet-50 (M). So the marks replace that list.

Any other case goes to the heap: other bytes, a mark that is set, another thread, a block below 4 KiB, or no plan. After the first other size in an iteration, the cursor stops until the next entry. So a wrong plan costs a block of the heap, and two blocks never share a byte.

| Case | Answer |
|---|---|
| A tensor that outlives its iteration | It keeps its marks. The next take of that place goes to the heap |
| A tensor that outlives the session | It keeps the pool. The pool counts its live blocks, and the last deleter ends it |
| Fork | A child has a copy of the pages and of the marks. Its session is over, so its cursor stands, and it takes from the heap. Its deleters clear its own marks |
| Way back | The cursor stops, and each take goes to the heap. Live blocks end by their deleter. No block moves |

**One kind of planned storage.** The marks tell if somebody uses a place, which only the run knows. The columns of a region tell where a slot lies, which its plan knows. The backed state of the pool of a region takes its storage from the same class, so the base has no second pool.

**Device memory, later.** The forms, the rows, the plans and the marks hold offsets and counts and no address. Nothing reads or writes a free block. So a pool of a device is the same object over another source of pages.

## Axes

| Axis | What is stated | Who checks it | What is refused |
|---|---|---|---|
| Type | `Demand`, `SlotId`, the index of a class | The compiler | A raw number as bytes |
| Refinement | The ground of a demand, `Refined` counts | `satisfies_v` at each door | A fill or a place on a guess |
| Usage | An admission is spent and refunded one time | `Budget`, a linear admission | A second refund, a lost admission |
| Effect | `admit` reads the limit: `IO` and `Block` at the start | The context of the mint | A read of the limit on the hot path |
| Lifetime | A place ends before its pool. A proof of a backed pool ends before its block | The count of the live blocks, the scoped view | The end of a pool with a live block, an address of an ended pool |
| Provenance | Sizes come from the arguments of a caller or from a file | Checked products, the bounds of the rows | A size that wraps or that no bound checked |
| Representation | No byte of a free block is read or written | `PlacePool` has no View | A header inside of a block |
| Space | `constant_demand_of`, the bound of the net | The fold, the mint | A pipeline past the limit |
| Size | The rows, the slots and the classes of the learner | `Index` and the bounds of the learner | A row past them. It has no forms |
| Mutation | One writer for each row and each cursor | `SoleWriterProof` | A second writer |
| Staleness | Forms belong to the row that they name | The print of the row, then the guard | A plan of another row |
| Overflow | Each product and each sum of a form | The checked set of `fixy/Core.h` | A form that wraps |
| Synchronization | A take waits for nobody | No lock in the doors | A lock in a door |
| BarrierStrength | Release at a deleter, acquire at a take | The model checker, ThreadSanitizer | A mark that two takes see as clear |
| Complexity | O(1) at a take, and one word for each 256 KiB | The bench row | None |

These axes say nothing here: Security, Protocol, Trust, Observability, Precision, Reentrancy, Version, Regime, FpMode (the learner uses no float), SyscallSurface, ControlFlow, CallShape, StackUse, GlobalState, Stdio, HwInstruction, SimdIsa and MemoryScope.

**Net.** The net of the pipeline gets two new edges:

- Detect to build gets the work kind `SizesOnly` on the channel that is there.
- Publish to the thread of the program gets a `HandoffSlot`, where the newest table replaces the old one.

No side of them waits, so they add no wait edge and no cycle to `marked_system_of_stage_graph`. The ledger is a row of stores.

## Failure cases

| Case | Answer |
|---|---|
| Wrong form | The bytes at the take differ, so the heap serves it, and the class gets its next form |
| Fork | See "Second step: planned places". The ledger of a child keeps the rows of its parent. No thread is missed, because the pool has none |
| Two Vigils | One row, one cursor and one pool each. The cursor belongs to the thread that holds the Vigil |
| Thread that ends | Its live blocks end by their deleter on another thread |
| Container with a limit | `admit` fails for the pool. There is no pool, and the heap serves. The limit is read at the start and when a pool grows |
| Model that changes | Another print, or another row of takes. The cursor stops, the heap serves, and the row learns again |
| Foreach optimizer | One op has 444 inputs (M). The recorder keeps a record of each of them, up to 4,096 inputs and 4,096 outputs. So the forms of the op know each output |
| Region that is evicted | The forms live in the learner and not in the region. A row goes only when 8 newer ones came |
| Wrong guess | It opens only `settle`: one fault for each page that left too early |

## Measurements

The host is a virtual machine with 224 CPUs of an EPYC 9754. Landings and builds ran beside, with a load of 95 to 470. "Fenced" means reserved cores through `loop bench`. The setting of the huge pages was `defer`. No row is of record in the sense of the bench harness. The rows decide the order of the work.

### Sizes known before the op

PyTorch 2.15, random weights, 16 threads. The rows are counts and no times. "Classes" are the different numbers that need a form. "Known" is the share of the blocks from 4 KiB on that were known, from the size in "Whole at size" on.

| Program | Ops | Slots | Classes | Whole at size | Known | Wrong bytes |
|---|---|---|---|---|---|---|
| GPT-2 small training, dropout, mask, clip, AdamW with foreach, new batch and length each time | 2,453 | 1,378 | 15 | 3 | 100 % | 0 |
| ResNet-50 training, one size | 740 | 611 | 17 | 2 | 100 % | 0 |
| ResNet-50 inference, new batch and image size | 230 | 270 | 17 | 3 | 100 % | 0 |
| BERT base, mask, new batch and length | 537 | 266 | 8 | 2 | 100 % | 0 |
| GPT-2 small word by word, growing cache | 447 | 298 | 9 | 3 | 100 % | 0 |
| Llama, 8 layers of 1,024, new length | 598 | 305 | 11 | 2 | 100 % | 0 |
| T5 training, new batch, source and target length | 4,030 | 1,775 | 15 | 4 | 100 % | 0 |
| Eight experts, sizes from the data | 345 | 221 | 37 | Never | 14 % | 0 |

"Whole at size n" means: before the size number n, counted from 0, each block was known. A polynomial of the bytes in place of the classes needs up to 7 sizes.

### Bytes inside of an op

The profiler of PyTorch gives the share of the bytes that stand inside of ops: 58.4 % in the training and 51.4 % in the inference of ResNet-50. BERT has 4.3 %, Llama 1.6 %, GPT-2 0.2 to 0.4 %, T5 and the experts 0 %. No output of the recorder shows them. oneDNN reorders its data there.

Such a take is a constant part of an input or an output of its op. When the sizes of the op are known, that ratio gives 94.6 to 100 % of the takes. That is 94.4 to 100 % of the bytes. The inference of ResNet had 5 wrong takes of 1,465, and the other programs had 0.

### Cost of the learner

Fenced, one core at 2.2 GHz, whole numbers only.

| Slots | 266 | 1,378 | 26,625 (66,345 ops) | 33,072 (69,528 ops) |
|---|---|---|---|---|
| First region, us | 15.0 | 52.7 | 714 | 862 |
| Each new size, us | 1.9 | 7.3 | 121 | 148 |
| Evaluation of a new size, us | 0.3 | 1.2 | 15 | 18 |
| State, bytes for each slot | 8.1 | 4.5 | 2.4 | 2.5 |

### Plan for a new size

Fenced, the packer of the regions (`RegionPacker`) through `compute_memory_plan`, median of 7 rounds, 100 iterations of six programs.

| Ops / slots | 230 / 270 | 537 / 266 | 598 / 305 | 740 / 611 | 2,453 / 1,378 | 4,030 / 1,775 | 4,423 / 2,037 | 60,000 ops (H) |
|---|---|---|---|---|---|---|---|---|
| Packing, us | 21 | 66 | 76 | 335 | 840 | 1,110 | 1,436 | 112,600 |

- The pool equals the load, which is the least pool, in the inference programs. In training with changing sizes it is 0 to 9.6 % above.
- Equal sizes give an equal plan, because the packing is a function of the slots. So a plan out of right forms is the plan of the recording.
- A plan that keeps the old order and only moves the offsets takes 0 to 26.7 % more pool than a new packing. So a new size gets a new packing.

### Activation of a region

Fenced, median of 3 runs. The second number is the resident memory that the activation adds.

| Pool | Slots | First | Again, nobody wrote the pool | Again, pool written |
|---|---|---|---|---|
| 16 MiB | 100 | 62 us, 0 | 12.7 ms, 16 MiB | 0.52 ms |
| 128 MiB | 100 | 45 us, 0 | 109 ms, 128 MiB | 2.9 ms |
| 700 MiB | 100 | 55 us, 0 | 634 ms, 700 MiB | 14.6 ms |
| 242 MiB | 60,000 | 0.48 ms, 0 | 209 ms, 242 MiB | 5.7 ms |
| 1,322 MiB | 60,000 | 0.49 ms, 0 | 0.40 ms, 0 | Not measured |

Past 1 GiB the span goes back to the kernel, so the last row has no old bytes. The rest of an activation, with no pages and no fill, takes 37 to 62 us for 100 to 1,000 slots. For 60,000 slots, it takes 0.47 to 0.54 ms. A switch is an activation, the copy of the live slots and the walk over the shared ops. It was not measured apart.

### PyTorch behind each allocator

A probe behind `c10::SetCPUAllocator`. Fenced, 8 threads with a core each, 3 runs of 9 iterations. Each cell has three numbers: the milliseconds of an iteration, its page faults, and the peak of the process in MiB. The time is the median of the medians. The peak is the one after the first four iterations, with the weights and the libraries in it.

| Allocator | BERT base, 4 x 128 | ResNet-50 training, 4 x 224 | GPT-2 small training, 2 x 64 |
|---|---|---|---|
| glibc | 249 / 25,700 / 1,410 | 370 / 38,000 / 1,474 | 767 / 251,000 / 3,488 |
| glibc that keeps all pages | 216 / 2 / 1,418 | 318 / 3 / 1,479 | 546 / 46,000 / 3,532 |
| jemalloc | 246 / 26,100 / 1,419 | 575 / 235,700 / 1,441 | 920 / 350,000 / 3,444 |
| mimalloc | 217 / 41 / 1,449 | 311 / 0 / 1,500 | 548 / 387 / 3,646 |
| snmalloc, memory only | 1,449 | 1,547 | 3,659 |
| Heap of the base, no plan and no purger | 217 / 0 / 1,411 | 321 / 245 / 1,558 | 535 / 56 / 3,771 |
| Pool of the plan | 216 / 0 / 1,406 | 317 / 303 / 1,391 | 535 / 46 / 3,386 |

- The spread of the medians is below 6 %, but larger in two programs. GPT-2 has 849 to 1,242 ms with jemalloc and 539 to 841 ms with mimalloc. ResNet has 358 to 433 ms with glibc, 551 to 720 ms with jemalloc and 309 to 334 ms with mimalloc. snmalloc ran on normal cores.
- The rows of the pool give the free memory of the four iterations before the plan back one time (`malloc_trim`). Without it, glibc keeps that memory, and the peaks are 1,438, 1,699 and 3,736 MiB.
- In 27 iterations, no take had another size, and no place was still in use.
- The time comes from pages that stay. mimalloc and the heap of the base have it too.
- The plan adds the lowest peak at that time: 3.5 % and 1.7 % below jemalloc, 10 and 11 % below the heap of the base. In BERT, the difference of 0.3 % is noise.

### Types

`constant_demand_of<Vigil>()` gives 8,576 bytes. `BackgroundThread`, `IterationDetector` and `TraceRing` give 0. A Vigil has 17.5 MiB after its construction and 39.6 MiB 100 ms later (H).

### Fills that exist

One populate in place of the first touches saves 27 % with small pages and 34 % with huge ones (H). The arena of a region takes 237 us in place of 336 us for 1,000 ops (H).

### Plan of one iteration

Calculated on the recorded takes past 2 MiB of five programs on the meta device. A block that begins and ends in one iteration has a place in the pool. Each other one lies in the range of the heap, at the lowest free place. The numbers are MiB.

| Program | Floor, whole run | New range, whole run | Floor, from the plan on | Blocks that cross | Pool | Together | Over the floor | Whole run with the learning |
|---|---|---|---|---|---|---|---|---|
| ResNet-50 training, 32 images | 2,730 | 2,912 | 2,730 | 90 | 2,659 | 2,749 | 0.7 % | 2,912 (2 iterations) |
| ResNet-50 training, sizes 160 to 256 | 3,464 | 3,496 | 2,654 | 0 | 2,659 | 2,659 | 0.2 % | 3,496 (4) |
| GPT-2 training, 8 x 256 | 5,561 | 5,785 | 5,561 | 1,072 | 4,613 | 5,685 | 2.2 % | 5,785 (2) |
| GPT-2 training, length 64 to 512 | 8,812 | 9,428 | 8,812 | 0 | 8,812 | 8,812 | 0.0 % | 8,812 (4) |
| BERT base inference, 32 x 16 to 512 | 882 | 1,019 | 882 | 0 | 882 | 882 | 0.0 % | 882 (4) |

- The two GPT-2 programs share one optimizer, so the state of the second one stood before its trace.
- One iteration is enough. No block of the 14,455 takes after the learning crossed an iteration.
- What crosses is the state of the optimizer from the first step: 948 MiB of blocks in 1,072 MiB of pages. The other 124 MiB are the ends of units of 2 MiB that an earlier block had touched. The heap could give them back, because a block of 9.4 MiB in 10 MiB never uses its tail.
- The learning costs the peak of the heap in the first 2 to 4 iterations. Only rows and forms in the store end that.

### Split of the thread pool

The real pool of the base (`PoolHost`) with a plan of the host (`HostPlan`), a chain of `y = x * a + b`, small pages, median of 144 loops. "Own" means: the output takes the place of the input of the loop before, with the same split. "Cold" is a place that was written more than 1 GiB ago. "Moved" has the two places of "own", but each loop shifts its split. The rows of 1 and 8 workers are fenced. The rows of 64 workers have five runs on two hosts.

| Block | Workers | Own, us | Moved, us | Cold, us | Cold / own |
|---|---|---|---|---|---|
| 4 MiB | 1 | 146 | 146 | 340 | 2.32 |
| 32 MiB | 1 | 2,222 | 2,201 | 2,721 | 1.22 |
| 128 MiB | 1 | 10,508 | 10,473 | 10,338 | 0.98 |
| 4 MiB | 8 | 58 | 95 | 153 | 2.62 |
| 16 MiB | 8 | 453 | 448 | 693 | 1.53 |
| 32 MiB | 8 | 1,277 | 1,252 | 1,415 | 1.11 |
| 128 MiB | 8 | 5,671 | 5,669 | 5,674 | 1.00 |
| 32 MiB | 64 | 440 to 697 | 1,015 to 1,342 | 437 to 583 | 0.84 to 0.99, second host 0.67 and 0.82 |
| 128 MiB | 64 | 1,483 to 1,908 | 3,888 to 4,458 | 1,525 to 1,793 | 0.94 to 1.03, second host 0.90 and 0.91 |

- The warm place gives nothing at 64 workers and at 128 MiB. At 32 MiB it gives 22 % on one worker and 11 % on 8. The loop does nothing else, so an op that computes gets less. So no rule of the places reads the split.
- At 4 to 16 MiB it gives more, and no rule is necessary there. The plan of a small model is small as a whole.
- One fact to keep: with another split, a loop is 2 to 3 times slower at 64 workers. It then reads its input out of the caches of other workers. The pool already gives each grain to the same worker for one count of grains (`Grains` of `WorkerPool.h`). So two loops over one size take one count.

### Proof of the first write

The question is whether each slot is written before an op reads it. The plan alone does not prove it. The birth of a slot is the op that gives it, and a maker gives bytes with no value. In the eight programs, 414 of 10,248 slots come from a maker. The first use of 202 of them writes them whole (`bernoulli_`), and nobody uses the other 212 (batch norm). So 0 slots had no proof.

A fill at the activation is no proof either. It covers only the first iteration, and a slot on the bytes of an earlier slot reads those.

## Left out

| Idea | Why |
|---|---|
| Predictor that watches the place of each call | The recorder and the row of the takes know more, and a guess holds memory for nothing |
| Pages filled ahead for a pool | A pool keeps its pages. A helper that starts together with a fast writer gains almost nothing (64 MiB: 63.6 ms alone, 55.0 ms with one helper, 134.6 ms with four) |
| Label long or short for each site | No lower peak in five programs (K) |
| Private stock of blocks for each thread | A peak up to 34 % higher, and no more warm bytes (K) |
| Same part of a block for the same worker | See "Split of the thread pool" |
| Predictor of the row of the sections | Only a fill could use it |
| Hints out of sessions and pipelines while they run | Their places stand from the mint |
| Capacity from the history of a call site | The base has no capacity guess |

## Tests

The references are glibc, jemalloc, mimalloc and snmalloc. A shim puts each one before the program, in a measurement only.

| Test | What it shows |
|---|---|
| Each step | One table beside main, with the rows of rule 7 |
| Refused uses | Each wrong use has a fixture that must not compile |
| Addresses | The same program runs with the purger on, off, and with one that returns pages at random. The row of positions and offsets is equal |
| Learner | The eight traces are test data, with dimensions only. The counts of "Sizes known before the op" are the limits |
| Packer | For each trace, a plan out of forms equals the plan of the recording, slot by slot |
| Pool | A stress of takes and deleters on two threads under ThreadSanitizer, and the model of the marks. Two live blocks never share a page |
| No fill | A region with a maker and no whole write gets its fill. Two fixtures of schemas: `empty` then `add_`, and `empty_like` then `bernoulli_` |
| Wrong on purpose | A plan with each size plus one page: the program gives the same bits, and the pool serves nothing |
| Counts | Ready and unused bytes: the bytes of the pool with no live mark, at the end of each iteration and at rest |
| PyTorch | The programs of "PyTorch behind each allocator", a data loader with workers, a tensor that outlives the session, a tensor that ends on another thread, and `resize_` |
| Gate | The takes of real programs are cells of the allocator, so the gate holds their peak beside main |

## Order of the work

The counts of lines are estimates, with the tests.

1. **Planned pool.** An activation takes no block and writes no byte. About 350 lines. It needs nothing. It is done when an activation of 700 MiB takes less than 0.1 ms and adds 0 MiB, also the second time.
2. **Arenas at rest.** The stages give their arenas back. About 120 lines, after the smaller log of the recorder, in the same files. The step is not necessary if a pipeline at rest then holds less than 2 MiB there.
3. **Learner that only counts.** The print of a row, `SizesOnly`, `SizeForms`, and the counts in the status. About 900 lines, after the smaller log of the recorder. The steps that read the forms do not start in two cases on real models of the vessel: more than 0.1 % of the bytes are wrong, or fewer than 90 % of the blocks are known after 4 sizes.
4. **Tensors of PyTorch**, for sizes that repeat, in two parts:
   - The allocator of c10 over the heap of the base, behind the switch. About 200 lines, after the new range of large blocks. It does not wait for the learner.
   - `PlacePool` and the plan out of the row of the takes. About 900 lines. It gives the peak. This part is not necessary if the heap alone stands within 2 % of the pool in the programs of "PyTorch behind each allocator".
5. **Bands and ledger.** About 500 lines, with the six facts of a part and the footprint of a pipeline. The users are the pool, the log, the arenas and the mint of a pipeline. Until then, steps 1 to 4 use plain counts. The step is not necessary if a container with 64 MiB starts and ends well without it.
6. **New size in the pool.** The forms, the packing at the entry, and the ratio of the takes inside of ops. About 400 lines, after step 3 and the planned places of step 4.
7. **New size under the guard.** The first call of a new size follows a computed region. About 600 lines, after step 3.
8. **Forms in the store.** A saved session keeps the forms and the row of the takes. It comes after step 3.
9. **Pool with no fill.** It comes with the first kernels of Crucible.

The allocator gets one more piece beside these steps: one populate call for a block that its mint writes whole, and for the arena of a region.

How the steps join other work:

- A pool is one take of units of 2 MiB, so it asks nothing of the form of the new range of large blocks.
- The marked end of a region lets the next row start in the pool of the last one.
- `UntilReplaced` is the word of the block of a pool.
- The footprint of a pipeline takes `constant_demand_of`.
- Only a model whose session records gets a plan. So each model that learns to replay, such as one with keyword arguments, also gets this memory.

## What a change of the region format would give

Nothing here needs it, and only the owner of the project decides it. The plan as forms in `RegionNode` would give one region for each row of ops, in place of one for each size. Then the cache of 8 regions serves any count of sizes.

## Not known

- The time of a take out of the real pool. The probe used a lock and a list for each place, and the real pool has marks.
- A host with two sockets and no virtual machine, and a GPU. The rows of 64 workers ran beside a load of 160 to 270, so an idle host can show more.
- The plan of one iteration counts takes past 2 MiB on one thread, and no take inside of an op. The probe with PyTorch has them all, but for programs of one size.
- The models are real architectures with random weights. No real data set, no gradient checkpoint and no `torch.compile` ran.
- The ratio of a take was judged with the sizes of its op at hand. The chain from the forms to the takes ran in no program.
- How often two iterations of a real training loop have an equal row of takes. A data loader, a log line and a save can stand between them.
- The rows of a training iteration as the detector cuts them. The probe cut its own iterations, and no code of the detector folded their prints.
- No kernel of Crucible exists. So "each kernel writes its outputs whole" is a rule for later, and no test has it.
