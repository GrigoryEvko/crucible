# Lifetimes

Each block of memory states when it ends. Each borrow states what must still be alive. The compiler compares the two.

The same design tells what each byte of Crucible is. The compiler finds almost each fact. A closed list of mechanisms gives the facts that only the run knows.

A life is a type, so it holds no byte and runs no code. Brands name the lives, and the compiler reads them with reflection. The plugin gets no rule for it.

## Terms

| Term | Meaning |
|---|---|
| Life | The span from one start to one end. A type names it |
| Brand | The type that names a life (`foundation/Brand.h`) |
| Region | The bytes that belong to one life |
| Owner | An object that ends a block, such as `Box` or `HeapArray` |
| Holder | The object that has the owner as a member |
| Borrow | A value that reads the object of an owner, such as `Ref<T, Brand>` |
| Fact | An answer about a byte that a check, a door or the allocator reads |

## Lives from the shortest to the longest

| Life | When it ends | Brand | What shows the enclosing life |
|---|---|---|---|
| Call | The body of a scope door returns | The scope brand, or `CallLife<Name, Body>` for a door that names its body | The captures of a body that the brand names |
| Epoch | One round of an arena ends | `EpochOf<Tag>` | Nothing, because two arenas can have one tag |
| Joined thread | The thread joins its parent | `child_thread<Parent, ...>` | The brand of the parent |
| Object | The holder ends | The tag of the member | The order of the members |
| Lease | The last lease ends, in the run | The tag of the family | Nothing at compile time |
| Process | Never | `StaticStorageBrand` | It encloses each other life |

The table shows the usual order. Two lives have an order in the types only when the structure of the program shows that one encloses the other.

`DefaultBrand` names no life. It outlives nothing.

A brand is a proof only when a door of that life gave the object its place. The class of an object can state the brand of an outer call, or of static storage, while the object itself is a local one. Thus, no borrow of such an object gets the brand that its class states.

`ref_of_static<^^object>()` is the one door of the process. It reads from the reflection that the object stands at namespace scope and that nothing ends it. An object with a destructor stands in an `Immortal` or a `ProcessLazy`, and the door lends the object in the holder. A const target of that brand is an object that no thread writes.

## Shortest life first

1. The compiler starts with the shortest life that the type of a value names.
2. A value that depends on some lives holds a row of them. It is valid only while all of them are open. When they have an order, the shortest one decides.
3. The compiler takes a longer life only when the structure proves it.
4. With no proof the answer is no, and the code does not compile.

The shortest life is the weakest claim. In `Graded`, a grade moves only toward the weaker claim. Thus, a life can become shorter with no proof, and it can never become longer.

## One question

`Outlives<Long, Short>` is true in these cases:

- The two are the same life, and the brand names one run: a call, an epoch, or the process.
- `Long` is the process.
- `Long` encloses `Short`, directly or through calls.
- From step 4 on: the two are members of one class, neither can move out, and `Long` stands first.

A named tag can name many arenas at one time, so it does not outlive itself.

The compiler derives each case. No class can state that it lives as long as the process, that its brand names one run, or that one arena outlives a different one. An object that needs an object of a different arena owns a share of that arena.

Each check asks about its own life:

| Check | Question |
|---|---|
| `LeavesScope` | Does the result name this call? |
| `FrameResult` | Does each borrow in the result name a call that is still open? |
| `JoinedValue`, `LentValue` | Does each borrow that the body of a joined thread or of a fork gives back name a call that is still open? |
| `StoresNoBorrowOutside` | Does each stored borrow outlive the object that keeps it? |
| `ArenaKeeps` | Does each borrow in the object outlive the arena? |
| `SendableBeside` | Does each borrow outlive the join of the thread? |
| `SendableOwned` | Does each borrow live as long as the process? |
| `check_end_order`, the last-member check of a thread | Does the lender outlive the borrower? |

No value that names a call leaves the door of that call. Thus, each other call that a result names is still open, and the first three checks ask for no order.

The two `Sendable` checks keep their second condition: no thread writes the object while a different thread reads it. A long life does not prove that. For the same reason, the body of a joined thread gives back a loan through which one can write only when two threads can write the object at the same time.

## End of a block

The `Place` parameter of an owner states where the block is and when it ends. The heap has three ends:

| Word | Meaning | What the compiler refuses |
|---|---|---|
| `WithHolder` | The block ends with its holder | A move out of the holder, and a replacement |
| `UntilReplaced` | The owner stays in its holder, and a new block can replace the old one | A move out of the holder |
| `HandedOn` | The owner can leave, and the block ends with its last owner | Nothing |

```cpp
class Vigil {
    Box<Cipher, WithHolder> cipher_;
    HeapArray<Op, UntilReplaced> ops_;
    Box<Region, HandedOn> next_region_;
};
```

These rules apply:

- Each member that owns a block has one of the three words. A member with no word gives one error at its own line.
- In a function nobody writes a word. The default argument of `Place` reads the scope of its use, and it gives `HandedOn`.
- A function that a class declares writes `HandedOn` for each owner that it takes or returns by value.
- An owner changes its word one time, when it settles into a member.
- A member moves together with its holder, but it does not leave it. Its move constructor reads the caller at compile time and accepts only a move constructor.
- A `HandedOn` member in a class that never moves states its reason in an annotation.
- An owner with no move, an object of an arena and a static object have no word. Their types give the answer.

A word that claims too much does not compile where the code breaks it. A word that claims too little is safe, but the allocator then loses a fact.

## Borrow of a block

| Owner | Life of the borrow |
|---|---|
| `WithHolder` | The holder |
| `UntilReplaced`, `HandedOn` | The call that lends it |

Two objects of one class have one type. Thus, a borrow with the life of a holder stays inside a call or goes into a later member of the same object. A door that pairs two objects compares their run-time ids.

A `View` names no life. It stays in one function, where the plugin follows it.

## Marked end of a region

`Outlives` tells that one life lasts longer than a different one. It does not tell that one region ended before the next one started. The marked end proves that.

Each region has one door that ends it. The door takes the owner by value, ends the objects and gives the empty storage. The next region starts in that storage:

```cpp
auto empty = end_region(std::move(old_pool));
auto pool = start_region(std::move(empty));
```

A `Hole` does this for the storage of one `Box`. A region gets the same form.

- **One content.** The empty storage is linear, and it is the storage itself. Thus, two contents never stand in the same bytes. The proof of one region does not fit a different region, also in a loop.
- **No fit.** If the next region does not fit, the door gives the empty storage back first. Then it takes the storage of the next region.
- **No user.** Empty storage that nobody takes goes back at the end of its own life.
- **Values that stay.** If the next region reads a value of the old one, that value moves out before the end.
- **End in the run.** The last release of a lease calls the same door.

Some regions end at a point of a stream and leave no storage, such as the recorded ops of one forward. Their end is a record in the stream, at its position. A reader takes the end from that record. It does not conclude an end from the start of the next region.

If a record can lack a read, the region stays open until the last op that can hold that read.

## One machine for regions, channels and queues

A region, a channel, a queue, a pool and the heap do one thing: contents come and go in places.

| Part | Content | Order of the ends | Way back of the empty place |
|---|---|---|---|
| Ring | An item in a slot | First in, first out | The published tail |
| Box channel | A message | First in, first out | The heap |
| Loop of chunks | A chunk with a part of a content | First in, first out | The cell in which the chunk came |
| Recording buffer | The records of a segment | First in, first out | A set of bits |
| Merge | An item in a slot of a producer | None | The turn word of the slot |
| Epoch arena | One round | Together | The end of the round |
| Tensor pool | The tensors of one plan | Together | The marked end |
| Lease | One compiled region | None | The last release |
| Heap | A block | None | The bin, or an envelope to the owner |

### Life of a place

| State | Side that holds the place | How the place leaves the state |
|---|---|---|
| Empty | The side that starts | It claims the place and writes the content |
| Started | The side that starts | It publishes the content |
| Live | The side that ends | It uses the content and ends it |
| Ended | The side that ends | It gives the place back |

Only the publish and the give-back cross a thread. Each one is a release store that the other side reads with acquire, and the permission of the place moves with it. The life of a content starts at the publish and ends before the give-back. Thus, no borrow of a content can pass the give-back of its place.

### Use of a content

- **Take.** The value moves out as an owner with `HandedOn`, and the place is empty at once.
- **Visit.** The body gets a borrow in place. Its life is the call, and the place goes back after the body.
- **Loan.** The borrow goes to a different thread with a ticket. The ticket comes back as a message, and then the content can end.

### Facts of a part

Each part keeps its own code, because each has its own hot path. But each part states the same six facts, and the compiler derives them where it can:

1. The bytes of one content.
2. The largest number of places. It counts the live contents, the contents that a side has in hand, and the empty places that the part keeps.
3. The sides: which thread starts and which thread ends, and if it is one thread or many.
4. The order of the ends.
5. What a start does when no place is empty: it waits, it refuses, it grows to a stated limit, or it ends the oldest content.
6. The most that a side holds back before it publishes or gives back.

`foundation/alloc/PlaceFacts.h` holds the facts and the concept `StatesPlaces`. A part that cannot state a bound does not satisfy it. `foundation/alloc/Demand.h` folds the bytes of the contents from their types, and `bound_part` gives the most memory of a part.

The order of the ends selects the marks. Ends that come together, first in first out, or last in first out cost one mark for the part. Ends with no order cost one mark for each place, such as a turn word, a bit or a generation. Thus, a part states the strongest order that is true.

### Settle before a wait

One store for many items is cheap, so a side can publish late or give back late. Then the other side can wait for a place that is already empty.

A side settles before it waits, sleeps or ends. It publishes each started content and gives back each ended place. The door of each wait takes a proof of that. `OutboxFlushed` is this proof for the heap of a thread, and each other part that holds something back gives one too.

### Many sides

- **Many that start.** The order of the arrivals is a merge, and a receive carries `Nondet`. Lanes that the reader visits in a fixed order have no merge, as in `LaneRing`.
- **Many that read one content.** The content ends with its last reader. The part counts the readers, or it takes the lowest of their positions.
- **Many that take.** Each content goes to one of them, and the claim is one atomic step. A steal from a deque has this form.
- **Reader with no place.** A reader of a snapshot copies the bytes and compares a counter. It gets no borrow, so the writer does not wait for it.

### Life of the part

1. The part outlives its two ends and each content in it. A frame door or the order of the members proves that.
2. The side that starts marks the end of the stream. A receive has three answers: an item, empty, or closed.
3. The side that ends takes each content that remains. A linear content goes through a named drain door.
4. If one side goes away early, the other side gets a refusal and no wait. The end of a crashed side gives its places back.

### Answers of the nets

The interaction nets of `foundation/algebra/net/` read these facts. A start is a send, an end is a receive, an empty place is a free slot, and the number of places is the capacity. Thus, one graph holds the messages and the memory of a pipeline, and the checks answer at compile time:

- **No second content.** `check_liveness` refuses a start before the end when the part has one place.
- **No wait with no end.** A start that waits for an end is an edge of the graph. A cycle with no empty place does not compile. A place that a side holds back does not count, unless that side settles before each wait.
- **Enough places.** `message_bounds_v` gives the most messages that a protocol has under way, and the channel of the session has at least that many places.
- **Largest number of bytes.** The footprint is the sum of the places times their bytes. Steps in sequence take the maximum, and steps in parallel take the sum.
- **One result.** A graph with no undeclared merge gives the same result for each schedule.

The words of linear logic name the same parts. An owner is a wire that one user takes one time. A borrow is a split with a return ticket, and the ticket ends the life of the borrow. An empty place is a credit, as a `Hole` is.

The net is the specification and the proof, and plain code runs it. Inside one function the plugin counts the uses of each wire, so no net is necessary there.

## Facts of each byte

The compiler derives one record for each type. `foundation/core/ByteFacts.h` holds the kind, the source and the movement. The engine of `foundation/core/TypeFold.h` joins the facts of the parts at their places, with the rules of the walk engine of `foundation/core/TypeWalk.h`. Each fact has an axis of `fixy/Axis.h`:

| Fact | Axis | Answer | Reader |
|---|---|---|---|
| Kind | Representation | A value, an address, a word of an owner, a shared word, padding, or one of some types | The doors of copy, compare, fill and hash |
| Meaning | Type, Refinement | The strong type of a number | Each signature |
| Owner | Usage | The owner, and the grade of its use | The allocator |
| Life | Lifetime | The row of lives, and the end of the block | The checks in this document |
| Access | Mutation, Synchronization | The thread or the permission that can write | The `Sendable` checks |
| Source | Provenance, Security | Own data, outside data or a secret | The parsers, and the clear of a secret |
| Movement | Usage, Representation | Copy, move as bytes, save or send | The store, the channels and the wire |
| Count | Size, Space | The largest number of elements and of bytes | The footprint of a pipeline |

These rules apply:

- A byte with no answer is a compile error. No fact has a default answer.
- A class states a fact by hand only where reflection cannot see it, such as a secret or a foreign handle.
- Each check reads the record. A check has no walk of its own over the parts of a type.
- The compiler derives a record only when a door or a check asks for it.
- Each padding byte has a name, and each number of a product class has a strong type.

## Facts of the run

A type cannot give each answer. This list is closed:

| Question | Mechanism | Result of a failure |
|---|---|---|
| Which object of one class is it | `Identity` | The door ends the process |
| Is the value still there | The generation in its key | The key gives none |
| Does somebody use it | A count of lends or of leases | A change ends the process, and an end waits for the last lease |
| How large is it, how far is it | A count or a position | An error in a `Result` at the boundary |
| What does the machine have | The answer of the kernel on pages, nodes and cores | A fixed answer that is safe on each host |

These rules apply:

1. A fact of the run exists only where a type cannot give the answer. The text of the mechanism states why.
2. Each question has one mechanism. A second mechanism for the same question is a defect.
3. The text of each mechanism states the writer, the readers, the memory order, the cost and the result of a failure.
4. The code asks one time, at the boundary. After that a type holds the answer, such as `Index<N>` or `Refined`.
5. An id, a clock and an answer of the kernel never change a result, a hash or an address. The effect row holds this rule: such a value carries `Nondet`, and a context with no `Nondet` cannot read it.

## One time for the whole library

Bytes come into the program only through the doors of the base: the heap, the arenas, the mapped pages, the messages and the foreign views. Each door asks for the record of the type.

Thus, a future type gets its facts with no line of code. A type that gives no answer does not compile at the door. Code outside the base gets no other way to bytes, because the quarantine refuses each added `new`, raw pointer and C memory call.

A type that no door sees, such as a local class, gets its answer from one check file. The file walks the classes of the library and accepts no byte without a kind and no padding without a name.

The design has two limits. The memory of PyTorch is foreign, so a descriptor gives its facts and no door of Crucible ends it. A std object has no record until it moves onto the base.

`misc/FORESIGHT.md` describes how the sizes, the lives and the plans of these facts decide the place of each block before the program asks for it.

## Lives in the foundations

- **Row:** the row of lives stands beside the effect row. The effect row states what the code does, and the row of lives states what must be alive. The join is the union, without each life that outlives a different life of the row.
- **Axis:** `Axis::Lifetime` takes the atom `within<Life>`. The gate of a binding asks that each borrow in the payload outlives that life.
- **Numbers:** a memory plan uses the same order with steps. A `TensorSlot` lives from `birth_op` to `death_op`.
- **Order of ends:** it selects the place of the blocks.

| Order of ends | Place |
|---|---|
| Together | One arena, or one block when it is not larger than the separate blocks |
| Last in, first out | A stack |
| First in, first out | A ring |
| No order | The heap |

## Users

| Part | What it reads |
|---|---|
| Allocator | The end of each block, which blocks end together, and the empty storage of a region |
| Channel and queue | A message is an owner with `HandedOn`, or a value that holds no borrow. An empty slot goes back as each empty place does |
| Interaction net | The six facts of each part that crosses a thread |
| Session | The same as a channel. A loan in a message keeps its run-time id |
| Permission | Nothing. A token holds no block, and its own type gives its rules |
| Memory plan | The steps of each slot, and the marked end of a region |

## Names

- `DurabilityLattice` tells how long saved state stays: for one request, one program or all machines. It is about no block of memory.
- `foundation/Lifetime.h` keeps its name. It is about the start of an object over bytes.
- New types use the word `Life`.

## Order of the work

The work goes from the shortest life to the longest. Each step lands alone.

1. **Call.** A borrow of a local object gets the brand of its own call. A borrow of an open outer call can leave an inner one.
2. **Epoch.** Add `foundation/core/Life.h` with `Outlives` and the row of lives. `with_bump_arena` names its body in the brand, because `ArenaKeeps` asks `Outlives` about that call. The end of an epoch gives the empty arena.
3. **Joined thread.** The thread doors and `SendableBeside` also ask `Outlives`. The thread doors name their bodies in the brand in this step, because a door names its bodies only together with the first check that asks for them.
4. **Object.** This step has four parts:
   - A check of the member order for `Vigil`, `BackgroundThread` and `CrucibleContext`. It depends on no other step.
   - `Option` and the other containers hold an owner that stays in its place.
   - Each member in the library gets its word, in one change of about 440 lines.
   - The end of a tensor pool gives its empty storage to the next pool.
5. **Lease.** Each region arena holds a share of its kernel arena (`foundation/core/ArenaShare.h`), and no tag states the order of two arenas. The last release ends the arena.
6. **Process.** Each check accepts the borrow that `ref_of_static` gives (`foundation/core/Ref.h`). The tables and the region registry of the process stand at namespace scope.

Three parts go beside these steps:

- **Machine.** The channels, the queues, the arenas, the pools and the heap state their six facts. Each wait takes a proof that its side is settled. The net of the pipeline reads the facts, and the footprint is a fold over that net.
- **Record.** Add `foundation/core/ByteFacts.h` with the kind, the source and the movement of each byte. The present checks move onto it one after the other, and each one deletes its own walk.
- **Facts of the run.** Each mechanism of the closed list gets its text. A second mechanism for one question goes away.

After the record, the product classes follow class by class: each padding byte gets a name, and each number gets a strong type.

## Proof for each step

- Each refused use has a fixture that must not compile.
- Each correct program that a previous check refused gets a test that compiles.
- The machine code of the hot doors stays the same. If a step adds an instruction to a hot path, the work stops, and the owner decides.
- The compile cost of each step is measured on the unit of `Vigil.h`. The record replaces the walks of the checks, so the cost of all checks together must fall.
