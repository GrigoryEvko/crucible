#pragma once

// Structured spawning: the rationale a spawn that no join ties to the
// frame has to state, and the two mints that fan work out and collect it
// again.
//
// Design notes:
//
//  1. mint_spawn carries the throws gate.  foundation/permissions/
//     PermissionFork.h checks a callable's own noexcept specification and
//     nothing else, because the control-flow atom is a fixy name and that
//     header is below fixy.  Its comment assigns the structural check
//     here, and this is where it lands: a callable whose type carries the
//     throws atom anywhere in its type tree is refused.  A noexcept
//     declaration is a promise the callable can break, and a throw
//     through a structured join tears the join rather than unwinding it.
//
//  2. The three rationale atoms live here rather than in fixy/atoms/,
//     because nothing lifts them.  They carry Axis::Protocol and no
//     effect row, because stating a justification performs no operation.
//     The roster sits beside them, and its two checks are in the check
//     file of this header.  Rule L003 of
//     fixy/Collision.h reads detach_with and syscall_only: a borrow
//     together with a spawn that no join ties to the frame is refused.
//
//  3. The runner of mint_parallel_for is the frame door of each shard
//     (foundation/core/Frame.h).  A body gets the ViewMut of the elements of
//     its shard and the ShardPlace of the shard, and it names no region.  The
//     shards stay in the Record of the runner, which no body names, so no
//     door of a body reaches the run of a shard beside its ViewMut.  The
//     ViewMut of shard I carries the tag of shard I as its brand, so the
//     ViewMuts of two shards name two brands, and their runs do not overlap.
//     The runner splits the region with the frame door split_in of
//     fixy/OwnedRegion.h, and the door rebuilds the parent from the shards
//     that its body gives back.  A rebuild has to consume the thing it
//     reissues, so no helper mints a parent Permission from nothing.
//
//     mint_parallel_for_n takes the count of the shards at run time.  The
//     region keeps its permission for the call, and the runner lends the run
//     of shard s, [shard_start(n, shards, s), shard_start(n, shards, s + 1)),
//     to one body through the key of its frame.  The ViewMut of each shard
//     carries the name of the split of the call as its brand, so it carries
//     no index.  The ShardSpot of the shard gives the index and the first
//     element.  Independent parts run the shards in ranges, as for a loop of
//     grains.  Waiting parts give each shard a thread of its own, because
//     two shards that wait on each other on one thread never end.  So a call
//     on waiting parts of more shards than the cap of the factor of the
//     parallelism rule ends the process before a shard runs.
//
//     A body keeps no run of a shard through a capture (rule 9 of
//     foundation/Closure.h), so the caller holds no second writer after the
//     join.  One route stays open: a generic body can keep its run in an
//     object of static storage of the deduced type of the run, such as a
//     static Option of decltype(shard).  The brand of the run is the fresh
//     name of the split or the brand of the caller of a grain loop (design
//     note 7), and it comes through a template argument, so the rule
//     brand-escape gives no finding.  The rule process-wide-state refuses such
//     an object in include/, src/ and vessel/.  Only a deliberate author
//     writes it, so no type closes it.
//
//  4. mint_spawn takes the coupling of its bodies as a template argument
//     with no default, and the budget of its children as a parameter.  The
//     two arms are mint_permission_fork of fixy/concurrent/PermissionFork.h
//     (one thread per child, needs Effect::Bg) and
//     mint_permission_fork_inline of foundation/permissions/PermissionFork.h
//     (bodies in child order on the calling thread).  choose_spawn_arm
//     gives the arm.  Bodies that wait on each other, such as the two sides
//     of a channel, always get one thread each: on one thread the first
//     wait never ends, because the other body runs only after it returns.
//     Their liveness then does not change with the budget or with the host.
//     The gate of independent bodies refuses each body that can write an object
//     that two threads can write, such as an Atomic or a channel (rule 13 of
//     foundation/Closure.h).  Such a body could wait there for a sibling that
//     runs after it.  A body can read such an object through const, such as a stop
//     flag, because no sibling writes it.  A count or a sum comes back as the value
//     of its body.
//     A PoolHost and a cell of foundation/Sharded.h pass, unless the context of
//     the spawn owns Nondet, which their doors ask before they show what another
//     thread did.  The gate reads types, so it does not see a wait on an object of static
//     storage, a file, a socket or other state of the kernel.
//     For independent bodies, fixy/concurrent/ParallelismRule.h chooses
//     from the budget and the count of the children (its shape child_threads).
//     A working set in the private cache of one core runs inline, and so does a
//     set whose work does not pay for the starts of the threads.  A larger one
//     starts one thread per child.  The context carries no workload axis, and
//     foundation/effects/Ctx.h tells a fork to take its budget as a parameter.
//     The context must still own Effect::Bg and Effect::Alloc, because the
//     choice happens at run time and the spawning arm must be admissible.
//     mint_spawn_on_host is the door of a test: it reads the facts of a host
//     that the test gives, so a test runs the mint under each cache size with
//     no global state.
//
//     mint_parallel_for, mint_parallel_for_n, for_each_grain_range and
//     for_each_cut take the parts of their loop and a budget.  The parts
//     state the coupling and give the workers.  independent_parts(host)
//     holds a PoolHost of
//     fixy/concurrent/PoolHost.h, whose seats started one time, so the loop
//     starts no thread.  waiting_parts() gives each shard a thread of its
//     own, and waiting_parts(ranges) gives one to each range of a loop of
//     grains.  choose_parallel_for_threads gives the count of the workers.
//     Waiting parts get one thread each, for each budget and each host,
//     because two of them on one thread never end.  For independent parts
//     the parallelism rule gives the whole decision.  A sequential decision
//     runs every part on the calling thread.  A parallel one of
//     mint_parallel_for runs one grain of one host.run for each worker of
//     its factor, and the grain of worker w runs every part whose index is w
//     modulo the count of the workers.  The two loops of grains run their
//     ranges as one call of the host instead (design notes 7 and 8).  One
//     worker per part, whatever the size of the work, makes a region in the
//     private cache of one core pay for N workers, and it runs slower than a
//     loop.
//
//     The parts also give the gate of the body.  A loop of independent parts
//     refuses each body that can write an object that two threads can write, as
//     mint_spawn does, and the body writes its result into the part that the
//     loop lends.  A region of const elements lends no part to write.  Shards
//     that only read then give one result each through a loop over a region of
//     the results, with the run in reads().  The loop also refuses its own
//     elements where two parts can write such an object through them (rule 14 of
//     foundation/Closure.h): an element of an input, of a window, of the run or
//     of a CheckedSegments whose cell a const element still lets a part write, and
//     an element of a shard or of another output that holds a borrow that leads to
//     a cell.  When the elements that the parts write hold cells of their own, no
//     capture and no element leads to a cell as const either.  Two classes pass
//     both rules, because their state shows a body with no tag of Nondet nothing
//     of its siblings.  A body adds its progress to a cell of
//     foundation/Sharded.h, and it runs a loop of its own on a PoolHost, also on
//     the host of the outer loop.  The loops give their body no context, and a
//     capture of one is refused, so the inner loop names a context of namespace
//     scope.  Limit: the gate does not ask the work that a body gives to the
//     host.  Two halves of a join there can wait for each other, and so can two
//     grains of a loop of a worker.  Some parts that each do so can hold each
//     seat, so the loop never ends.
//     A loop of waiting parts admits each such body.  That body counts
//     on its siblings, so a loop never gives it fewer parts than the call
//     states.  The call of a loop of shards states their count, and each waiting
//     shard gets a call, also one with no element.  waiting_parts(
//     ranges) states the count of the ranges, and a loop of ranges takes no
//     waiting_parts() with no count.  A loop of fewer grains than ranges gives
//     FewerGrainsThanRanges before a range starts, and it does not compile when
//     the types hold the two counts.
//
//     The parts give the gate of the context (CtxRunsParts).  Independent
//     parts take a context that owns Block, because the caller parks on the
//     latches of the joins of the pool, and no Nondet: the result of a loop
//     is fixed by its parts, so the race of the steals stays inside the
//     pool (the gate of fixy/concurrent/WorkerPool.h).  Waiting parts start
//     threads and join them, so they take a context that owns Bg and Alloc.
//
//  5. The parallel factor of independent parts is a choice of speed and not
//     of result: a worker runs its parts in the order of their indexes, and
//     each part writes only its own run.  Waiting parts cannot run on the
//     calling thread, so a thread door that starts no worker of theirs ends
//     the process.  waiting_parts_with_options is the door of a test: it
//     gives the threads of waiting parts options of a test, such as the
//     options that the thread door refuses, with no global state.  The
//     threads of independent parts are the seats of the host, whose plan and
//     options the caller gives to mint_pool_host.
//
//     The threads of waiting parts and of a spawn begin where the parallelism
//     rule says for the bytes of the call (ThreadBegin of fixy/os/ThreadTasks.h):
//     near the calling thread for a set that fits one L3 cache with some room, and
//     on the CPUs that Linux chooses for a larger set (order_starts_for).  Options
//     that state it keep their choice.
//
//  6. The shards of mint_parallel_for write their runs at the same time, so
//     a body that reads an element of the region through a borrow of its own
//     races a second shard.  The run of a View, a Ref, a pointer or a
//     reference has no name in its type.  So a body captures no borrow of a
//     plain object (rule 9 of foundation/Closure.h), and the runs that the
//     bodies read enter through the door: reads(inputs...) before the body.
//     The runner lends each body the run of each input after the place, as a
//     View or a StridedView of const elements.  These inputs are admitted,
//     and no other:
//         View, StridedView                  a borrow
//         ViewMut, StridedViewMut            a unique borrow, which the loop
//                                            reads through a const reference
//         HeapArray, MaskedArray, FixedArray an owner of one run, which the
//                                            loop reads through view()
//         OwnedRegion of another tag         a region apart from the written
//                                            one
//     A caller of each other class, such as a class of two owners, gives the
//     View of each run.
//
//     An OwnedRegion owns its run alone, and a door that consumes a region
//     leaves it with no byte.  So a region of another tag shares no byte with
//     the written region, and the runner compares nothing.  For each other
//     input the runner compares the bytes of its run with the bytes of the
//     region one time (shares_bytes of foundation/core/Region.h), on the
//     calling thread, before the split.  A byte that the two share ends the
//     process, and the text names the input.  A brand takes no place of the
//     compare.  The brand of a region is the scope brand of its door, so the
//     brand of an input is always a different one, and no brand tells that a
//     ViewMut input and the region are apart.  A ViewMut that moved into a
//     region leaves its old name with no element (foundation/core/Region.h),
//     so the old name as an input takes the compare and gives no element.
//
//     A compare of two runs says nothing of an object that an element names
//     and that lies in neither run.  So each element of an input is
//     Shareable and holds each object that it names in its own bytes
//     (ReadInput), and so does each element of a region that takes a compared
//     input.  A class that states sendable{} (foundation/Transfer.h) passes
//     with its statement: its author proves that a second shard writes none
//     of the objects that the element names.
//
//     The elements of a shard go to the thread of the shard while a second
//     shard runs, so an element that holds a writing View, or a reference to
//     a plain object, lets two shards write one object with no capture.  So an
//     element of a region is SendableBeside, or the region is const and its
//     element is Shareable.  A form that cuts one output into the parts of its
//     shards takes for_each_cut (design note 8), which cuts the output itself.
//
//     Each loop of the runner lends its elements to a body on another thread,
//     and the frame of that body ends before the loop returns.  So no element
//     that a body writes can keep a borrow, such as an Option of a Ref: the
//     type does not tell a Ref of an object that outlives the loop from a Ref
//     of a local of the body.  A body fills the elements with an index or a
//     number, or the caller writes the borrows after the loop.  A door for such
//     elements comes with the lives of the objects (misc/LIFETIME.md).  The
//     element of an input keeps no borrow behind a const door either (ReadInput).
//
//     Reads holds a reference to each input, and the runner reads the inputs
//     when the loop starts.  So an owner or a region that a door consumed in
//     the mean time gives an empty run.  A Reads does not copy and does not
//     move, so it is an argument of the one call that takes it, and no name
//     keeps it past the life of an input.
//
//  7. for_each_grain_range is the loop over the grains of a plan
//     (GrainPlan of foundation/core/Reduce.h): the grain g holds the units
//     [g * Grain, (g + 1) * Grain) of a run, and the last grain holds the
//     rest.  The loop takes the run as a View, the slots as a ViewMut of one
//     slot for each grain, and the outputs as a ViewMut each in cuts(), which
//     holds one value for each unit.  The parts give the count W of the
//     ranges at run time: the count of waiting parts, the count that a test
//     states for independent parts (independent_parts_of_shape), or else the
//     count of the parallelism rule for the bytes of the loop, at most the cap
//     of its factor.  The rule also gives the order of the members that take
//     the ranges: the near ones for a set in L3, and members spread over the
//     dies for a set that the memory feeds.  Range r holds the grains
//     [shard_start(grains, W, r), shard_start(grains, W, r + 1)).  A waiting
//     part runs its range as one span.  Independent parts run one call of the
//     W ranges on the host
//     (for_each_span of fixy/concurrent/WorkerPool.h), whose members take
//     spans of whole grains: the owner of a range from its front, each other
//     member from its back.  Each grain writes the slot of its own index, so
//     the member of a span changes no bit of a result.
//
//     The check comes first, one time for each call, on the calling thread,
//     and an error writes nothing: a run of another count than the plan gives
//     RunCountMismatch, and slots or a cut output of another count give
//     OutputCountMismatch.  A plan of fewer grains than the waiting ranges gives
//     FewerGrainsThanRanges, and a plan of no grain runs no body.  A
//     RunAndCarries plan reads the slots as the
//     carries of the grains and writes its one cut output, which can be the
//     run.  An output of a scan that shares some elements of the run, and is
//     not the run, gives PartialOverlap.  So no careless call ends the
//     process.
//
//     The runner then takes the run of the slots and of each cut output into
//     the state of the loop, and it lends the part of each span to the copy
//     of the body of that span alone: a ViewMut of the brand of its output,
//     through the key of its frame (ParallelForFrameKeyDoor).  The words of
//     the ranges give each grain to one span, so no two spans share an
//     element.  The body gets a GrainRange, which only the runner mints with
//     no check (GrainRangeKeyDoor), and the part of each cut output of a Run
//     plan beside it.  The slots and the cut outputs are ViewMuts, each the
//     one writer of its run, so they share no byte by their types.  The run
//     is a View, which proves nothing.  So the runner compares the bytes of
//     the run with each output that the spans write one time, and a share
//     ends the process.  Each route to such a share is a deliberate cut, such
//     as a ViewMut of slots cut from the run of the input.  The body obeys the
//     policy of the body of mint_parallel_for, and a span of no grain gets no
//     call.
//
//  8. for_each_cut is the loop of the same runner over the units of a plan
//     of one unit in each grain, with no run and no slots: the plan holds the
//     count of the units, cuts() holds the outputs that the ranges write, and
//     windows() holds the inputs that the ranges read.  The parts give the
//     count W of the ranges as in design note 7, and range r holds the units
//     [shard_start(units, W, r), shard_start(units, W, r + 1)).  A cut output
//     is a ViewMut, cut at its elements, a StridedViewMut of a static rank,
//     cut on axis 0, or the CheckedSegments of foundation/core/Reduce.h, cut
//     at its segments.  A window input is a StridedView of const elements of
//     a static rank, cut on axis 0.  The runner keeps the run of each output
//     in the state of the loop, and the body of a span gets the part of the
//     span of each output and of each input, in their order, through the
//     frame doors of foundation/core/Strided.h and Reduce.h.
//
//     The check comes first, one time for each call, on the calling thread,
//     and an error writes nothing: a cut output of another count of units
//     gives OutputCountMismatch, and a window of another count gives
//     RunCountMismatch.  Fewer units than the waiting ranges give
//     FewerGrainsThanRanges.  A window that shares a byte with a cut output gives
//     PartialOverlap, unless the window is the output itself: the same first
//     element, the same element type, the same sizes, and the same stride on
//     each axis of more than one position.  Such a window is in place, and
//     the part of a span of the window holds only elements that the span
//     writes.  The elements and the starts that a CheckedSegments reads give
//     PartialOverlap when they share a byte with a written run.  So no
//     careless call ends the process.  The body obeys the
//     policy of the body of a grain loop, and it reads each other run through
//     windows().

#include <fixy/Atom.h>
#include <fixy/Axis.h>
#include <fixy/OwnedRegion.h>
#include <fixy/Throws.h>
#include <fixy/atoms/Ctrl.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/ByteSeal.h>
#include <foundation/Closure.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Record.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Strided.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Instance.h>
#include <foundation/reflect/RefusalParts.h>
#include <foundation/reflect/TypeComponents.h>
#include <foundation/reflect/TypeList.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

// The three atoms that put a non-default spawn engagement in the type,
// per design note 2.  Each routes to Axis::Protocol, because a spawn
// engagement is itself a parent-child protocol, the same shape a binary
// session declares.
//
// A rationale rides as a fixed-string non-type template parameter rather
// than a free type parameter.  Two sites with different strings are then
// distinct types, so one grep over an atom name enumerates every
// justification in the codebase.  The emptiness check is a size
// comparison the atom runs on itself, so an empty literal is rejected at
// instantiation, before any consumer of the atom sees it.
namespace fixy::atom::spawn {

inline constexpr atom_seal atom_namespace_seal{};

// The same parameter type the atoms take, re-exported so a caller writes
// one here without reaching for the header that declares it.
template <std::size_t N>
using rationale = ::fixy::atom::ctrl::rationale<N>;

// The size of a fixed-string NTTP counts the trailing NUL, so an empty
// rationale has size 1.
template <::fixy::atom::ctrl::rationale Reason>
inline constexpr bool rationale_nonempty_v = (Reason.size() > 1);

template <::fixy::atom::ctrl::rationale Rationale>
struct detach_with final : atom_of<Axis::Protocol> {
    static_assert(rationale_nonempty_v<Rationale>, "detach_with<\"\"> rejected — Rationale must be non-empty. "
                                                   "Every detach() audit-trail must declare its non-engagement "
                                                   "reason in the type so `grep \"detach_with<\"` enumerates "
                                                   "every legitimate detach across the codebase. Replace the "
                                                   "empty literal with a descriptive justification (for "
                                                   "example, \"logger drain outlives container\").");
    static constexpr ::fixy::atom::ctrl::rationale reason = Rationale;
};

template <::fixy::atom::ctrl::rationale Rationale>
struct syscall_only final : atom_of<Axis::Protocol> {
    static_assert(rationale_nonempty_v<Rationale>, "syscall_only<\"\"> rejected — Rationale must be non-empty. "
                                                   "Raw clone(2) bypasses libc thread machinery and is reserved "
                                                   "for perf/bpf/cog loaders that genuinely need CLONE_VM / "
                                                   "CLONE_THREAD / CLONE_FILES semantics; the audit trail of "
                                                   "which loader and why is load-bearing.");
    static constexpr ::fixy::atom::ctrl::rationale reason = Rationale;
};

template <::fixy::atom::ctrl::rationale Rationale>
struct subprocess final : atom_of<Axis::Protocol> {
    static_assert(rationale_nonempty_v<Rationale>, "subprocess<\"\"> rejected — Rationale must be non-empty. "
                                                   "fork(2) / posix_spawn(3) creates a separate process image "
                                                   "that escapes the entire fixy:: type system; the script-side "
                                                   "opt-in guards the call site, this in-type atom complements "
                                                   "it with the audit-trail rationale.");
    static constexpr ::fixy::atom::ctrl::rationale reason = Rationale;
};

}  // namespace fixy::atom::spawn

namespace fixy::atom::detail {

// Samples, not a roster, and the name says which.
//
// Every member is a parametric atom, so the namespace walk that catches an
// unrostered plain atom has nothing to read here; fixy/Atom.h says why
// beside that walk.  The set still earns its place: two checks in the
// check file of this header read it, and they are what says a rationale
// atom is an atom on the axis it claims.
//
// It is a sample set rather than a family population because this family
// has no finite membership.  It is parametric over free-form justification
// text, so detach_with<"anything"> is an atom and no list can enumerate
// them.  The three strings below are placeholders chosen to instantiate
// the checks, not grades anybody writes.  Contrast observe_atom_roster,
// whose members are parameterised by a meaningful enumerator: that family
// is finite, its members are distinct grades, and it belongs in
// collision::all_atom_roster.  Joining these three would put three
// placeholder strings into the generated-rejection corpus as if they were
// grades.  sample_set_wrongly_joined() of fixy/collision/Report.h holds
// this distinction, so the name is load-bearing rather than descriptive.
using spawn_atom_samples = std::tuple<spawn::detach_with<"sample detach">, spawn::syscall_only<"sample clone">,
                                      spawn::subprocess<"sample fork">>;

}  // namespace fixy::atom::detail

namespace fixy::spawn {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

namespace detail {

// The std::tuple of the types of a foundation::reflect::Pack, in the shape
// that each_body_takes_its_child of foundation reads.
[[nodiscard]] consteval std::meta::info tuple_of_pack(std::meta::info pack) {
    return std::meta::substitute(^^std::tuple, std::meta::template_arguments_of(pack));
}

// True when the fork admits the context, the parent and the children, and
// each body takes the view of its own child.  The two packs are
// foundation::reflect::Pack, because CtxFitsSpawn reads PackType before
// this test.  The test is a function at namespace scope that is not a
// template, so no translation unit can specialize it to spawn a body that
// the fork refuses.  The tags are a std::vector copy: the arguments of the
// fork take their iterators, and std::meta::substitute takes no
// ReflectionList.
[[nodiscard]] consteval bool spawn_fits(std::meta::info ctx, std::meta::info parent, std::meta::info brand,
                                        std::meta::info children_pack, std::meta::info callables_pack) {
    const std::meta::info children = std::meta::dealias(children_pack);
    const std::meta::info callables = std::meta::dealias(callables_pack);
    const std::vector<std::meta::info> child_tags = std::meta::template_arguments_of(children);
    std::vector<std::meta::info> fork_arguments{ctx, parent};
    fork_arguments.insert(fork_arguments.end(), child_tags.begin(), child_tags.end());
    if (!std::meta::extract<bool>(std::meta::substitute(^^::fixy::concurrent::CtxFitsPermissionFork, fork_arguments))
        || !perm::detail::each_body_takes_its_child(ctx, brand, tuple_of_pack(children), tuple_of_pack(callables))) {
        return false;
    }
    // The arm on threads gives each body the context of its own thread, so
    // each body takes that context too (the context of a child of
    // fixy/concurrent/PermissionFork.h).
    return std::meta::extract<bool>(std::meta::substitute(
        ^^::fixy::concurrent::ForkBodiesTakeTheirChildren,
        {ctx, ^^::fixy::concurrent::detail::reference_site_, brand,
         std::meta::substitute(^^perm::detail::fork_pack_, child_tags),
         std::meta::substitute(^^perm::detail::fork_pack_, std::meta::template_arguments_of(callables))}));
}

// True when no callable's type carries the throws atom anywhere in its
// type tree.  Read by the mint's body, per design note 1.
template <typename... Callables>
inline constexpr bool no_callable_throws_v = !(::fixy::type_tree_contains_throws_v<std::decay_t<Callables>> || ...);

// The policy of a body of a spawn of independent bodies (design note 4).  The inline
// arm runs the bodies one after another on the calling thread, so no body can wait for
// a sibling.  The arm of threads asks its own policy, and the store gate of each arm
// is in the constraint of its mint.  Each body takes the context of its thread, so a
// context that owns Nondet gives the body the tag of rule 13 of foundation/Closure.h.
template <typename Ctx>
inline constexpr ::foundation::closure::DoorPolicy independent_body_policy{
    .crossing = ::foundation::closure::Crossing::SameThread,
    .calls = ::foundation::closure::QttGrade::One,
    .stores = ::foundation::closure::BodyStores::AskedByTheDoor,
    .waits = ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>
               ? ::foundation::closure::SiblingWaits::RefusedWithNondet
               : ::foundation::closure::SiblingWaits::Refused};

// The check of one body of a spawn of independent bodies, as a static_assert whose
// message is the verdict.
template <typename Body, typename Ctx>
consteval void check_independent_body_() noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, independent_body_policy<Ctx>, "mint_spawn");
    static_assert(verdict.is_admitted(), verdict);
}

}  // namespace detail

// The two substrate gates are folded into one concept so the declaration
// below carries a single requires clause.
// ChildrenPack and CallablesPack are foundation::reflect::Pack of the
// children and of the decayed bodies.
template <typename Ctx, typename Parent, typename Brand, typename ChildrenPack, typename CallablesPack>
concept CtxFitsSpawn = ::foundation::reflect::PackType<ChildrenPack> && ::foundation::reflect::PackType<CallablesPack>
                    && ::foundation::effects::IsCtx<Ctx>
                    && detail::spawn_fits(^^Ctx, ^^Parent, ^^Brand, ^^ChildrenPack, ^^CallablesPack);

// The gate of the door of a test (design note 4): the gate of mint_spawn,
// and a second context that owns Test, which only the testing door of
// foundation/effects/Effect.h mints.
template <typename Ctx, typename TestCtx, typename Parent, typename Brand, typename ChildrenPack,
          typename CallablesPack>
concept CtxFitsSpawnOnHost =
    CtxFitsSpawn<Ctx, Parent, Brand, ChildrenPack, CallablesPack> && eff::CtxOwnsCapability<TestCtx, eff::Effect::Test>;

// The coupling of the bodies of one spawn or one parallel loop, which the
// caller states (design note 4).
enum class BodyCoupling : std::uint8_t {
    // No body waits on another body of the call.  The bodies can run one
    // after another on one thread, and the budget chooses the arm.  mint_spawn
    // holds the statement: a body writes no object that two threads can write.
    Independent = 0,
    // A body can wait on another body of the call, for example on a message
    // through a channel.  Each body runs on a thread of its own.
    WaitOnEachOther = 1,
};

// The arm of one spawn.
enum class SpawnArm : std::uint8_t {
    // Each body in child order, on the calling thread.
    Inline = 0,
    // One thread for each body.
    ThreadPerChild = 1,
};

// The arm of a spawn of independent bodies from the count of the threads of
// the shape child_threads.  One thread is the calling thread, also for a spawn of
// one child.
[[nodiscard]] constexpr SpawnArm spawn_arm_of_count(std::size_t threads) noexcept {
    return threads == 1 ? SpawnArm::Inline : SpawnArm::ThreadPerChild;
}

// The arm of a spawn of children bodies of this coupling, with this budget, on
// this host (design note 4).  Bodies that wait on each other get one thread each
// for each budget and each host.  A test gives the facts of a host of its
// own, and mint_spawn asks spawn_arm_on_this_host.
[[nodiscard]] constexpr SpawnArm choose_spawn_arm(BodyCoupling coupling, ::fixy::concurrent::HostFacts const& host,
                                                  ::fixy::concurrent::WorkBudget budget,
                                                  std::size_t children) noexcept {
    if (coupling == BodyCoupling::WaitOnEachOther) return SpawnArm::ThreadPerChild;
    return spawn_arm_of_count(::fixy::concurrent::ParallelismRule::count_threads_for(
        host, ::fixy::concurrent::PartShape::child_threads, budget, children));
}

// The arm of a spawn on this host, through the count door of
// fixy/concurrent/ParallelismRule.h, which gives a count and no fact.
[[nodiscard]] inline SpawnArm spawn_arm_on_this_host(BodyCoupling coupling, ::fixy::concurrent::WorkBudget budget,
                                                     std::size_t children) noexcept {
    if (coupling == BodyCoupling::WaitOnEachOther) return SpawnArm::ThreadPerChild;
    return spawn_arm_of_count(::fixy::concurrent::ParallelismRule::count_threads(
        ::fixy::concurrent::PartShape::child_threads, budget, children));
}

// The count of the threads that run the shards of one parallel loop of
// shards of this coupling, with this budget, on this host (design note 4).
// Shards that wait on each other get one thread each.  Independent shards
// run on the workers of a PoolHost, so the rule prices each unit of their
// factor at the join of a worker of the pool (apply_pool_join_cost of
// fixy/concurrent/ParallelismRule.h).  A sequential decision gives one,
// which is the calling thread, and a parallel decision gives its factor,
// never more threads than shards.  A test gives the facts of a host of its
// own, and a loop asks parallel_for_threads_on_this_host.
[[nodiscard]] constexpr std::size_t choose_parallel_for_threads(BodyCoupling coupling,
                                                                ::fixy::concurrent::HostFacts const& host,
                                                                ::fixy::concurrent::WorkBudget budget,
                                                                std::size_t shards) noexcept {
    if (coupling == BodyCoupling::WaitOnEachOther) return shards;
    return ::fixy::concurrent::ParallelismRule::count_threads_for(host, ::fixy::concurrent::PartShape::pool_loop,
                                                                  budget, shards);
}

// The count of the threads of a loop on this host, through the count door,
// which gives a count and no fact.
[[nodiscard]] inline std::size_t parallel_for_threads_on_this_host(BodyCoupling coupling,
                                                                   ::fixy::concurrent::WorkBudget budget,
                                                                   std::size_t shards) noexcept {
    if (coupling == BodyCoupling::WaitOnEachOther) return shards;
    return ::fixy::concurrent::ParallelismRule::count_threads(::fixy::concurrent::PartShape::pool_loop, budget, shards);
}

// The parts of one parallel loop that wait on no other part (design note 4):
// the host whose workers run them.  The parts borrow the host for the call.
template <class Host>
class [[nodiscard]] IndependentParts final {
public:
    static constexpr BodyCoupling coupling = BodyCoupling::Independent;

    using Worker = typename Host::Worker;

    constexpr explicit IndependentParts(Host const& host CRUCIBLE_LIFETIMEBOUND) noexcept : host_{host} {}
    IndependentParts(Host const&& host) = delete("the parts borrow the host, so a temporary host ends before the loop");

    // Runs body(worker) on the calling thread as a worker of the host, and
    // gives the value of the body (host.run of fixy/concurrent/PoolHost.h).
    // The parts give no reference of the host, so no borrow of it leaves the
    // parts.
    template <class Ctx, class Body>
        requires ::fixy::concurrent::CtxVisitsPool<Ctx>
              && ::fixy::concurrent::PoolRunBody<std::remove_reference_t<Body>, Worker>
    [[nodiscard]] auto run(Ctx const& ctx, Body&& body) const noexcept {
        ::foundation::linear::lend_kept(body);
        return host_.run(ctx, static_cast<Body&&>(body));
    }

    // The shape of a grain loop that a test states, or no value when the
    // parallelism rule gives the count and the order (design note 7).
    [[nodiscard]] constexpr ::foundation::core::Option<::fixy::concurrent::CallShape> stated_shape() const noexcept {
        return stated_;
    }

private:
    template <class TestCtx, class OtherHost>
        requires eff::CtxOwnsCapability<TestCtx, eff::Effect::Test>
    friend IndependentParts<OtherHost> independent_parts_of_shape(TestCtx const& test, OtherHost const& host,
                                                                  ::fixy::concurrent::CallShape shape) noexcept;

    constexpr IndependentParts(Host const& host CRUCIBLE_LIFETIMEBOUND, ::fixy::concurrent::CallShape shape) noexcept
        : host_{host}, stated_{::foundation::core::Option<::fixy::concurrent::CallShape>::some(shape)} {}
    IndependentParts(Host const&& host, ::fixy::concurrent::CallShape shape) =
        delete("the parts borrow the host, so a temporary host ends before the loop");

    // The borrow of the host, as a reference member.  The rule view-escape
    // reads a reference member as a borrow at each depth of a class, so a
    // value of the parts that outlives its host is a finding.  The deleted
    // constructor from an rvalue refuses a temporary host, and no door gives
    // the reference out.
    Host const& host_;
    ::foundation::core::Option<::fixy::concurrent::CallShape> stated_{};
    // The seal refuses each byte route, so only the doors build the parts.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The count of a WaitingRanges whose ranges the run states.
inline constexpr std::uint32_t kRangesAtRunTime = 0;

// A count of waiting ranges that a type can state: at least one, and at most the
// cap of the factor of the parallelism rule.
template <std::uint32_t Count>
concept WaitingRangeCount = (Count >= 1) && (Count <= ::fixy::concurrent::parallelism_rule_detail::kMaxFactor);

// The parts of one loop of ranges that can wait on each other (design note 4):
// each range runs on a thread of its own, with the options.  Count is the count
// of the ranges, or kRangesAtRunTime for a count that the run gives.
template <std::uint32_t Count = kRangesAtRunTime>
    requires(Count == kRangesAtRunTime) || WaitingRangeCount<Count>
class [[nodiscard]] WaitingRanges final {
public:
    static constexpr BodyCoupling coupling = BodyCoupling::WaitOnEachOther;

    [[nodiscard]] constexpr ::fixy::thread::ThreadOptions options() const noexcept { return options_; }

    // The count of the ranges, one thread for each.
    [[nodiscard]] constexpr ::fixy::concurrent::RangeCount ranges() const noexcept { return ranges_; }

    // The same parts with at most one range for each of grains grains, and at
    // least one range.  A caller whose body waits for no sibling asks it for a
    // small loop, as the forms of ParallelTree.h and ParallelPointwise.h do.
    [[nodiscard]] constexpr WaitingRanges<> with_at_most(std::size_t grains) const noexcept {
        ::fixy::concurrent::CallShape const shape{.most_ranges = ranges_};
        return WaitingRanges<>{options_, shape.with_at_most(grains == 0 ? 1 : grains).most_ranges};
    }

private:
    template <std::uint32_t OtherCount>
        requires(OtherCount == kRangesAtRunTime) || WaitingRangeCount<OtherCount>
    friend class WaitingRanges;
    friend class WaitingParts;

    constexpr WaitingRanges(::fixy::thread::ThreadOptions const& options,
                            ::fixy::concurrent::RangeCount ranges) noexcept
        : options_{options}, ranges_{ranges} {}

    ::fixy::thread::ThreadOptions options_{};
    ::fixy::concurrent::RangeCount ranges_{1};
    // The seal refuses each byte route, so only the doors build the parts.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The parts of one loop of shards that can wait on each other (design note 4):
// each shard runs on a thread of its own, with the options.  The call of the loop
// states the count of the shards.  A loop of ranges takes WaitingRanges.
class [[nodiscard]] WaitingParts final {
public:
    static constexpr BodyCoupling coupling = BodyCoupling::WaitOnEachOther;

    constexpr WaitingParts() noexcept = default;

    [[nodiscard]] constexpr ::fixy::thread::ThreadOptions options() const noexcept { return options_; }

    // The waiting parts of a loop of ranges ranges, with the options of these.  A
    // count of no range, or past the cap of the factor of the parallelism rule,
    // ends the process.
    [[nodiscard]] constexpr WaitingRanges<> with_ranges(::fixy::concurrent::RangeCount ranges) const noexcept {
        CRUCIBLE_PRE(ranges.raw() >= 1 && ranges.raw() <= ::fixy::concurrent::parallelism_rule_detail::kMaxFactor);
        return WaitingRanges<>{options_, ranges};
    }

    // The same for a count that the type states, which the compiler checks.
    template <std::uint32_t Count>
        requires WaitingRangeCount<Count>
    [[nodiscard]] constexpr WaitingRanges<Count> with_ranges() const noexcept {
        return WaitingRanges<Count>{options_, ::fixy::concurrent::RangeCount{Count}};
    }

private:
    template <class TestCtx>
        requires eff::CtxOwnsCapability<TestCtx, eff::Effect::Test>
    friend WaitingParts waiting_parts_with_options(TestCtx const& test,
                                                   ::fixy::thread::ThreadOptions const& options) noexcept;
    constexpr explicit WaitingParts(::fixy::thread::ThreadOptions const& options) noexcept : options_{options} {}

    ::fixy::thread::ThreadOptions options_{};
    // The seal refuses each byte route, so only the doors build the parts.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The independent parts of a loop on the workers of host (design note 4).
// Complexity: O(1).
template <class Host>
    requires ::foundation::reflect::IsInstanceOf<Host, ^^::fixy::concurrent::PoolHost>
[[nodiscard]] constexpr IndependentParts<Host> independent_parts(Host const& host CRUCIBLE_LIFETIMEBOUND) noexcept {
    return IndependentParts<Host>{host};
}
template <class Host>
void independent_parts(Host const&& host) =
    delete("the parts borrow the host, so a temporary host ends before the loop");

// The independent parts of a grain loop of a stated shape on the workers of
// host, for a test or a bench (design note 7): the loop asks the pool for the
// ranges and the order of the shape in place of those of the parallelism rule.
// The test context is the authority of the shape.  Complexity: O(1).
template <class TestCtx, class Host>
    requires eff::CtxOwnsCapability<TestCtx, eff::Effect::Test>
[[nodiscard]] IndependentParts<Host> independent_parts_of_shape(TestCtx const& test,
                                                                Host const& host CRUCIBLE_LIFETIMEBOUND,
                                                                ::fixy::concurrent::CallShape shape) noexcept {
    static_cast<void>(test);
    return IndependentParts<Host>{host, shape};
}
template <class TestCtx, class Host>
void independent_parts_of_shape(TestCtx const& test, Host const&& host, ::fixy::concurrent::CallShape shape) =
    delete("the parts borrow the host, so a temporary host ends before the loop");

// The waiting parts of a loop of shards, each on a thread of its own with the
// default options of the thread door (design note 4).  Complexity: O(1).
[[nodiscard]] constexpr WaitingParts waiting_parts() noexcept { return WaitingParts{}; }

// The waiting parts of a loop of ranges ranges, each on a thread of its own
// (design note 7).  Complexity: O(1).
[[nodiscard]] constexpr WaitingRanges<> waiting_parts(::fixy::concurrent::RangeCount ranges) noexcept {
    return WaitingParts{}.with_ranges(ranges);
}

// The same for Count ranges, which the type states.  A loop whose type holds the
// count of its grains then refuses to compile with fewer grains.  Complexity:
// O(1).
template <std::uint32_t Count>
    requires WaitingRangeCount<Count>
[[nodiscard]] constexpr WaitingRanges<Count> waiting_parts() noexcept {
    return WaitingParts{}.with_ranges<Count>();
}

// The waiting parts of a loop with the options of their threads, for a test
// or a bench (design note 5).  The test context is the authority of the
// options.  Complexity: O(1).
template <class TestCtx>
    requires eff::CtxOwnsCapability<TestCtx, eff::Effect::Test>
[[nodiscard]] WaitingParts waiting_parts_with_options(TestCtx const& test,
                                                      ::fixy::thread::ThreadOptions const& options) noexcept {
    static_cast<void>(test);
    return WaitingParts{options};
}

// The parts of a loop of shards, whose call states the count of the shards.
template <class Parts>
concept ShardParts =
    ::foundation::reflect::IsInstanceOf<Parts, ^^IndependentParts> || std::same_as<Parts, WaitingParts>;

// The parts of a loop of ranges.  Waiting ranges state their count, because their
// body counts on its siblings (design note 4).
template <class Parts>
concept RangeParts = ::foundation::reflect::IsInstanceOf<Parts, ^^IndependentParts>
                  || ::foundation::reflect::IsInstanceOf<Parts, ^^WaitingRanges>;

// The parts of a loop.
template <class Parts>
concept LoopParts = ShardParts<Parts> || RangeParts<Parts>;

// A context that runs the parts of a loop (design note 4).  Independent parts
// run on the workers of a host, so their context owns Block for the park of
// the caller (CtxVisitsPool of fixy/concurrent/WorkerPool.h) and starts no
// thread.  Waiting parts start one thread each and join it, so their context owns
// Bg, and Alloc for the post of the join (the wait of the caller of
// fixy/os/ThreadTasks.h).
template <class Parts, class Ctx>
concept CtxRunsParts = eff::IsCtx<Ctx> && LoopParts<Parts>
                    && ((Parts::coupling == BodyCoupling::Independent && ::fixy::concurrent::CtxVisitsPool<Ctx>)
                        || (Parts::coupling == BodyCoupling::WaitOnEachOther
                            && eff::CtxOwnsAllOf<Ctx, eff::Effect::Bg, eff::Effect::Alloc>));

// A context that runs the parts of a loop of ranges.
template <class Parts, class Ctx>
concept CtxRunsRanges = RangeParts<Parts> && CtxRunsParts<Parts, Ctx>;

// The parts of a loop of grains grains whose body waits for no sibling: waiting
// ranges are at most one for each grain, and independent parts stay as they are.
// Complexity: O(1).
template <class Parts>
    requires RangeParts<Parts>
[[nodiscard]] constexpr auto parts_with_at_most(Parts const& parts, std::size_t grains) noexcept {
    if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
        return parts.with_at_most(grains);
    } else {
        static_cast<void>(grains);
        return parts;
    }
}

// The shape of the call of a loop of grains grains on the parts (design note 7):
// the count of its ranges and the order of the members that take them.  Waiting
// ranges state their count, and the loop refuses fewer grains before it asks.  A
// test states the shape of independent parts.  Else the parallelism rule gives both
// for the bytes of the loop, at most one range for each grain.  Complexity: O(1).
template <class Parts>
    requires RangeParts<Parts>
[[nodiscard]] ::fixy::concurrent::CallShape shape_loop_of(Parts const& parts, ::fixy::concurrent::WorkBudget budget,
                                                          std::size_t grains) noexcept {
    if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
        static_cast<void>(budget);
        static_cast<void>(grains);
        return ::fixy::concurrent::CallShape{.most_ranges = parts.ranges()};
    } else {
        return ::fixy::concurrent::ParallelismRule::shape_loop_or_stated(parts.stated_shape(), budget, grains);
    }
}

// The count of the ranges of a loop.  A form that runs its work on the calling
// thread for one range asks it.  Complexity: O(1).
template <class Parts>
    requires RangeParts<Parts>
[[nodiscard]] std::size_t count_loop_ranges(Parts const& parts, ::fixy::concurrent::WorkBudget budget,
                                            std::size_t grains) noexcept {
    return shape_loop_of(parts, budget, grains).most_ranges.raw();
}

// Where the threads of a call begin for the order that the parallelism rule gives its
// bytes (design note 5).
[[nodiscard]] constexpr ::fixy::thread::ThreadBegin thread_begin_of(::fixy::concurrent::MemberOrder order) noexcept {
    return order == ::fixy::concurrent::MemberOrder::spread ? ::fixy::thread::ThreadBegin::Anywhere
                                                            : ::fixy::thread::ThreadBegin::NearStarter;
}

// The options of the threads of waiting parts that work on the bytes of the budget.  Options
// that state where their threads begin keep it.  Complexity: the decision of the rule.
[[nodiscard]] inline ::fixy::thread::ThreadOptions thread_options_for(::fixy::thread::ThreadOptions options,
                                                                      ::fixy::concurrent::WorkBudget budget) noexcept {
    if (options.begin.is_none()) {
        options.begin = ::fixy::some(thread_begin_of(::fixy::concurrent::ParallelismRule::order_starts(budget)));
    }
    return options;
}

namespace detail {

// The body of the two spawn mints, on the facts of a host.  The arm of bodies
// that wait on each other is the fork of threads alone, so the inline arm is
// not part of that instantiation.
template <BodyCoupling Coupling, typename... Children, typename Ctx, typename Parent, typename Brand,
          typename... Callables>
    requires CtxFitsSpawn<Ctx, Parent, Brand, ::foundation::reflect::Pack<Children...>,
                          ::foundation::reflect::Pack<std::decay_t<Callables>...>>
[[nodiscard]] ::fixy::concurrent::thread_fork_result_t<Ctx, Parent, Brand, perm::detail::fork_pack_<Children...>,
                                                       perm::detail::fork_pack_<std::decay_t<Callables>...>>
spawn_on_host_(Ctx const& ctx, SpawnArm arm, ::fixy::concurrent::MemberOrder order,
               perm::Permission<Parent, Brand>&& parent, Callables&&... callables) noexcept {
    // Design note 1.  The clause above has already checked each callable's
    // noexcept specification through foundation's gate; this is the
    // structural half, which foundation cannot express because the atom is
    // a fixy name.
    static_assert(no_callable_throws_v<Callables...>,
                  "mint_spawn: a callable's type carries fixy::atom::ctrl::throws. A noexcept declaration is "
                  "a promise the callable can still break, and a throw out of a child tears through the join "
                  "instead of unwinding it. Remove the atom from the callable's type, or do not spawn it.");
    static_assert(
        (::fixy::concurrent::detail::ThreadForkValue<perm::detail::write_view_result_t<Callables, Children, Brand, Ctx>>
         && ...),
        "mint_spawn: the value of a body crosses from the thread of the body to the caller.  So each borrow in "
        "it is a loan of a call, an Option takes it by assignment, and it is Sendable (foundation/Transfer.h).");
    if constexpr (Coupling == BodyCoupling::Independent) {
        (check_independent_body_<std::decay_t<Callables>, Ctx>(), ...);
        if (arm == SpawnArm::Inline) {
            // The inline arm starts no thread, so it has no refusal.
            return ::fixy::concurrent::thread_fork_result_t<Ctx, Parent, Brand, perm::detail::fork_pack_<Children...>,
                                                            perm::detail::fork_pack_<std::decay_t<Callables>...>>{
                perm::mint_permission_fork_inline<Children...>(ctx, std::move(parent),
                                                               std::forward<Callables>(callables)...)};
        }
    } else {
        static_cast<void>(arm);
    }
    return ::fixy::concurrent::mint_permission_fork<Children...>(ctx, thread_begin_of(order), std::move(parent),
                                                                 std::forward<Callables>(callables)...);
}

}  // namespace detail

// The call returns once every child has joined, or with the RefusedFork of
// fixy/concurrent/PermissionFork.h when a thread of the fork did not start,
// and then no body ran and the parent comes back.  The coupling states whether
// a body can wait on another body, and the budget states the bytes the
// children touch together.  choose_spawn_arm gives the arm from the two, the
// count of the children and the facts of this host, per design note 4.  Each
// body borrows its child through a WriteView of the parent's brand, as the fork
// lends it.
//
// The budget prices a walk over the bytes.  Independent children that compute long
// on few bytes stay on the calling thread one after another, and nothing tells the
// caller.  Such a caller takes mint_permission_fork of
// fixy/concurrent/PermissionFork.h, which starts one thread for each child,
// whatever the bytes.
template <BodyCoupling Coupling, typename... Children, typename Ctx, typename Parent, typename Brand,
          typename... Callables>
    requires CtxFitsSpawn<Ctx, Parent, Brand, ::foundation::reflect::Pack<Children...>,
                          ::foundation::reflect::Pack<std::decay_t<Callables>...>>
[[nodiscard]] ::fixy::concurrent::thread_fork_result_t<Ctx, Parent, Brand, perm::detail::fork_pack_<Children...>,
                                                       perm::detail::fork_pack_<std::decay_t<Callables>...>>
mint_spawn(Ctx const& ctx, ::fixy::concurrent::WorkBudget budget, perm::Permission<Parent, Brand>&& parent,
           Callables&&... callables) noexcept {
    return detail::spawn_on_host_<Coupling, Children...>(ctx,
                                                         spawn_arm_on_this_host(Coupling, budget, sizeof...(Children)),
                                                         ::fixy::concurrent::ParallelismRule::order_starts(budget),
                                                         std::move(parent), std::forward<Callables>(callables)...);
}

// A spawn with a body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  No arm calls
// a body with a consume, so no coupling takes such a body.  The overload tests no call
// of a body, as the twins of the two forks do.
template <BodyCoupling Coupling, typename... Children, typename Ctx, typename Parent, typename Brand,
          typename... Callables>
    requires(::foundation::core::LinearBody<std::decay_t<Callables>> || ...)
             && ::fixy::concurrent::CtxFitsPermissionFork<Ctx, Parent, Children...>
             && (sizeof...(Children) == sizeof...(Callables))
void mint_spawn(Ctx const& ctx, ::fixy::concurrent::WorkBudget budget, perm::Permission<Parent, Brand>&& parent,
                Callables&&... callables) =
    delete("a body of a spawn holds a linear value by value, such as the end of a channel, and a spawn calls its "
           "bodies with no consume.  Give the two bodies to run_joined of fixy/os/ThreadTasks.h, which gives each body "
           "a thread of its own and calls it one time, or keep the linear value a local of the caller");

// mint_spawn on the facts of a host that a test gives, for a test (design
// note 4).  The test context is the authority of the facts.
template <BodyCoupling Coupling, typename... Children, typename Ctx, typename TestCtx, typename Parent, typename Brand,
          typename... Callables>
    requires CtxFitsSpawnOnHost<Ctx, TestCtx, Parent, Brand, ::foundation::reflect::Pack<Children...>,
                                ::foundation::reflect::Pack<std::decay_t<Callables>...>>
[[nodiscard]] ::fixy::concurrent::thread_fork_result_t<Ctx, Parent, Brand, perm::detail::fork_pack_<Children...>,
                                                       perm::detail::fork_pack_<std::decay_t<Callables>...>>
mint_spawn_on_host(Ctx const& ctx, TestCtx const& test, ::fixy::concurrent::HostFacts const& host,
                   ::fixy::concurrent::WorkBudget budget, perm::Permission<Parent, Brand>&& parent,
                   Callables&&... callables) noexcept {
    static_cast<void>(test);
    return detail::spawn_on_host_<Coupling, Children...>(
        ctx, choose_spawn_arm(Coupling, host, budget, sizeof...(Children)),
        ::fixy::concurrent::ParallelismRule::order_starts_for(host, budget), std::move(parent),
        std::forward<Callables>(callables)...);
}

class ParallelForRunner;

}  // namespace fixy::spawn

namespace foundation::core {

// The door of the runner of a parallel loop to the key of the frame doors
// (the doors of the owners above foundation/core/Frame.h).  Its one member is
// private, and ParallelForRunner of fixy/concurrent/Spawn.h is its one friend.
// The invariant: the runner reads the run of each shard that the split of its
// region cut, and it lends the run of a shard to one body at a time, with the
// tag of the shard as its brand.  The split cut the shards out of one run, so
// no two shards overlap.  A home owner row of utils/rule-table.txt keeps this
// definition in this header.
class ParallelForFrameKeyDoor final : ::foundation::NoObject<ParallelForFrameKeyDoor> {
    friend class ::fixy::spawn::ParallelForRunner;

    // The key of the frame doors, for the runs of the shards.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

// The door of the runner of a grain loop to the constructor of a range of
// grains (GrainRange of foundation/core/Reduce.h).  Its one member is private,
// and ParallelForRunner of fixy/concurrent/Spawn.h is its one friend.  The
// invariant: the runner checks the plan, the run, the slots and each cut
// output one time for each call (design note 7), and it cuts the grains of
// the plan into ranges with no gap and no overlap.  So each range that the
// member gives holds grains of its run and the one writer of the outputs of
// these grains, and the doors that take a range check nothing.  A home owner
// row of utils/rule-table.txt keeps this definition in this header.
class GrainRangeKeyDoor final : ::foundation::NoObject<GrainRangeKeyDoor> {
    friend class ::fixy::spawn::ParallelForRunner;

    // The range of the grains of a sum or a reduce of run from the grain
    // first, with one output for each grain, with no check.
    template <std::size_t Grain, class T, class Out>
        requires GrainRangeParts<Grain, T, Out>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr GrainRange<GrainInputs::Run, Grain, T, Out>
    make_run_range_(View<T const> run, GrainId first, Out&& out) noexcept {
        return GrainRange<GrainInputs::Run, Grain, T, Out>{run, View<T const>{}, first, static_cast<Out&&>(out)};
    }

    // The range of the grains of a scan of run from the grain first, one grain
    // for each carry, with the outputs of their elements, with no check.
    template <std::size_t Grain, class T, class Out>
        requires GrainRangeParts<Grain, T, Out>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr GrainRange<GrainInputs::RunAndCarries, Grain, T, Out>
    make_scan_range_(View<T const> run, GrainId first, Side<side::Carries, View<T const>> carries, Out&& out) noexcept {
        return GrainRange<GrainInputs::RunAndCarries, Grain, T, Out>{run, carries.value(), first,
                                                                     static_cast<Out&&>(out)};
    }
};

}  // namespace foundation::core

namespace fixy::spawn {

namespace detail {

// The run that the frame of a shard lends to its body: the ViewMut of the
// elements, with the tag of the shard as its brand.  A region of const
// elements lends the View of its elements, which no body writes.
template <typename T, typename ShardTag, bool = std::is_const_v<T>>
struct shard_run {
    using type = ::foundation::core::ViewMut<T, ShardTag>;
};

template <typename T, typename ShardTag>
struct shard_run<T, ShardTag, true> {
    using type = ::foundation::core::View<T>;
};

}  // namespace detail

template <typename T, typename ShardTag>
using shard_run_t = typename detail::shard_run<T, ShardTag>::type;

namespace detail {

// True for a class of a family of the inputs of reads() (design note 6).  The
// function is no template, so no unit can specialize it to admit a class.
[[nodiscard]] consteval bool is_read_family_(std::meta::info type) {
    if (!std::meta::has_template_arguments(type)) return false;
    std::meta::info const family = std::meta::template_of(type);
    return family == ^^::foundation::core::View || family == ^^::foundation::core::ViewMut
        || family == ^^::foundation::core::StridedView || family == ^^::foundation::core::StridedViewMut
        || family == ^^::foundation::core::HeapArray || family == ^^::foundation::core::MaskedArray
        || family == ^^::foundation::core::FixedArray || family == ^^::fixy::OwnedRegion;
}

// True when each object that an element names lies in the bytes of the
// element, or the class of the element states sendable{} (design note 6).  A
// compare of the bytes of two runs then sees each object that a body reaches
// through an element.  Complexity: linear in the parts of the element.
[[nodiscard]] consteval bool holds_its_objects_(std::meta::info element) {
    std::meta::info const bare = ::foundation::reflect::bare_type(element);
    std::meta::info const statement = ^^::foundation::transfer::sendable;
    bool const is_stated = std::meta::is_class_type(bare) && std::meta::is_complete_type(bare)
                        && ::foundation::reflect::carries_annotation(bare, statement);
    return is_stated || !::foundation::core::detail::holds_address_(bare);
}

// True for an element that can keep a borrow of the frame of a body: the walk of
// foundation/core/CaptureStore.h reaches a borrow slot from the element.  The body
// writes an element when its type is not const, and it writes a mutable member of
// each element.  Complexity: the walk.
[[nodiscard]] consteval bool can_keep_borrow_(std::meta::info element) {
    return ::foundation::core::detail::stores_borrow_in_(std::meta::add_lvalue_reference(element));
}

// True for an input that reads() admits: a class of a family of the inputs
// whose element two threads can read at the same time, whose element holds its
// objects, and whose const element keeps no borrow of the frame of a body, such as
// in a cell behind a const door.
[[nodiscard]] consteval bool is_read_input_(std::meta::info input) {
    std::meta::info const type = ::foundation::reflect::bare_type(input);
    if (!is_read_family_(type)) return false;
    std::meta::info const element = ::foundation::core::detail::template_argument_at(type, 0);
    return ::foundation::transfer::holds(element, ::foundation::transfer::Property::Share)
        && holds_its_objects_(element) && !can_keep_borrow_(std::meta::add_const(element));
}

// True for an element whose shards can run on threads of their own (design
// note 6).  A shard of a region of const elements only reads them.
[[nodiscard]] consteval bool is_shard_element_(std::meta::info element) {
    using ::foundation::transfer::Property;
    return ::foundation::transfer::holds(std::meta::remove_cv(element),
                                         std::meta::is_const_type(element) ? Property::Share : Property::SendBeside);
}

// Refuses an element that can keep a borrow of the frame of a body (design note
// 6), and gives true for each other one.  An element whose shards cannot run on
// threads of their own has the refusal of is_shard_element_.
[[nodiscard]] consteval bool refuse_borrow_element_(std::meta::info element, char const* door) {
    if (!is_shard_element_(element) || !can_keep_borrow_(element)) return true;
    ::foundation::reflect::refuse_with_parts(
        {door, ": the loop lends an element of type ", std::meta::dealias(element),
         " to a body on another thread, and the body could store a borrow of its own frame there.  That frame ends "
         "before the loop returns.  Fill the elements with an index or a number, or write the borrows after the loop "
         "on the thread of the caller"},
        element);
}

// True for a type whose const call can write a byte of its own object: the
// object holds a mutable member by value, at each depth, or a state that the walk
// cannot read.  An object holds no object of its own class, so the walk ends.
// Complexity: linear in the members that the object holds by value.
[[nodiscard]] consteval bool holds_mutable_part_(std::meta::info type) {
    namespace reflect = ::foundation::reflect;
    std::meta::info const bare = reflect::bare_type(std::meta::remove_all_extents(type));
    if (!std::meta::is_class_type(bare) && !std::meta::is_union_type(bare)) return false;
    reflect::TypeNode const root{bare, true};
    if (!std::meta::is_complete_type(bare) || reflect::holds_unreadable_state(root)) return true;
    for (reflect::TypeNode const& part : reflect::member_components_of(root)) {
        if (part.is_mutable || (part.is_held_by_value && holds_mutable_part_(part.type))) return true;
    }
    return false;
}

// True for a body whose shards share one copy on each member of a loop: a lambda
// whose copy is a copy of its bytes, and whose call writes none of them.  Each shard
// then reads the bytes that a copy of its own would hold, so no result tells the two
// apart.  Each other body is slower and as right: a class can have a second call, or
// a copy constructor that gives each copy an object of its own, so each shard has a
// copy of it.  Complexity: linear in the parts of the body.
[[nodiscard]] consteval bool shares_its_copy_(std::meta::info body) {
    namespace core = ::foundation::core::detail;
    std::meta::info const type = ::foundation::reflect::bare_type(body);
    return core::is_const_lambda_(type) && std::meta::is_trivially_copy_constructible_type(type)
        && !holds_mutable_part_(type);
}

// True for a region of the tag.
[[nodiscard]] consteval bool is_region_of_(std::meta::info input, std::meta::info tag) {
    std::meta::info const type = ::foundation::reflect::bare_type(input);
    std::meta::info const region = ^^::fixy::OwnedRegion;
    if (!std::meta::has_template_arguments(type) || std::meta::template_of(type) != region) return false;
    return std::meta::dealias(::foundation::core::detail::template_argument_at(type, 1)) == std::meta::dealias(tag);
}

// The run of an input, as a view of const elements: what each body reads.
// The call stays in the base, and a body gets only its result.
template <class In>
void run_of_input_(In const&& input) =
    delete("the run of a temporary input ends with it, so the runner takes the run of a named input");
template <class In>
[[nodiscard]] constexpr auto run_of_input_(In const& input CRUCIBLE_LIFETIMEBOUND) noexcept {
    namespace core = ::foundation::core;
    if constexpr (::foundation::reflect::IsInstanceOf<In, ^^core::View>) {
        return core::View<typename In::element_type const, In::extent>{input};
    } else if constexpr (::foundation::reflect::IsInstanceOf<In, ^^core::StridedView>) {
        return core::StridedView<typename In::element_type const, In::static_rank>{input};
    } else if constexpr (::foundation::reflect::IsInstanceOf<In, ^^::fixy::OwnedRegion>) {
        return ::fixy::mint_borrowed(input);
    } else {
        return input.view();
    }
}

}  // namespace detail

// An input of reads() (design note 6).
template <class In>
concept ReadInput = detail::is_read_input_(^^In);

// An input of a parallel loop over a region of the tag Whole.  A region of
// the tag Whole is no such input: its type does not tell it apart from the
// written region, so its caller gives the View of its elements, which takes
// the compare.
template <class In, typename Whole>
concept ReadInputBeside = ReadInput<In> && !detail::is_region_of_(^^In, ^^Whole);

// The run that a body gets for an input: a View or a StridedView of const
// elements.
template <ReadInput In>
using read_run_t = decltype(detail::run_of_input_(std::declval<In const&>()));

namespace detail {

// The reference to the input of a loop at position I, and the references to
// each input in their order.  The runner of the loop is the one reader.
template <std::size_t I, class In>
class ReadSlot {
    In const& input_;

    friend class ::fixy::spawn::ParallelForRunner;

public:
    constexpr explicit ReadSlot(In const& input) noexcept : input_{input} {}
};

template <class Positions, class... Inputs>
class ReadSlots;

template <std::size_t... Is, class... Inputs>
class ReadSlots<std::index_sequence<Is...>, Inputs...> : public ReadSlot<Is, Inputs>... {
public:
    constexpr explicit ReadSlots(Inputs const&... inputs) noexcept : ReadSlot<Is, Inputs>{inputs}... {}
};

}  // namespace detail

// The inputs of one parallel loop (design note 6): a reference to each input.
// The runner of the loop is the one reader of it.
template <class... Inputs>
    requires(ReadInput<Inputs> && ...)
class [[nodiscard]] Reads final {
    detail::ReadSlots<std::index_sequence_for<Inputs...>, Inputs...> slots_;

    friend class ParallelForRunner;

public:
    constexpr explicit Reads(Inputs const&... inputs) noexcept : slots_{inputs...} {}

    Reads(Reads const&) = delete("the inputs of a loop go to one call: write reads(...) as the argument of the call");
    Reads& operator=(Reads const&) =
        delete("the inputs of a loop go to one call: write reads(...) as the argument of the call");
    ~Reads() = default;
};

// The inputs of a parallel loop, as an argument of the call of the loop
// (design note 6).  Complexity: O(1).
template <class... Inputs>
    requires(ReadInput<Inputs> && ...)
[[nodiscard]] constexpr Reads<Inputs...> reads(Inputs const&... inputs) noexcept {
    return Reads<Inputs...>{inputs...};
}

// The Reads of reads() names each input, so a temporary input, which ends
// with the full expression of a declaration, binds to this deleted twin.  The
// twin takes an rvalue at each index of the inputs, which the kind missing-mark
// of the rule lifetime-twin reads as the answer for the borrowed inputs.
template <class First, class... Rest>
    requires(!(std::is_lvalue_reference_v<First> && (std::is_lvalue_reference_v<Rest> && ...)))
void reads(First&& first,
           Rest&&... rest) = delete("a temporary input ends before the loop reads it: name the input first");

// An input that reads() does not admit binds to this overload, so the refusal
// gives its reason.
template <class... Inputs>
    requires(!(ReadInput<Inputs> && ...))
void reads(Inputs const&... inputs) = delete(
    "reads() admits a View, a StridedView, a ViewMut, a StridedViewMut, a HeapArray, a MaskedArray, a FixedArray and an "
    "OwnedRegion of another tag.  The element of an input is Shareable, it names no object past its own bytes, and no "
    "const door of it keeps a borrow, because a body could store a borrow of its own frame there.  Give the View of "
    "each run of a class of another kind");

// The place of one shard in the region that the split of mint_parallel_for
// cut: the index of the shard among the N shards, and the position of the
// first element of the shard in that region.  The runner gives each body the
// place of its shard beside the ViewMut of its elements, so a body that
// reads a run of the whole at the position of its shard needs no address.
// Only the runner builds a place.
template <std::size_t N>
    requires ::foundation::core::IndexCount<N>
class [[nodiscard]] ShardPlace final {
    ::foundation::core::Index<N> index_{::foundation::core::index<0>()};
    std::size_t first_ = 0;

    constexpr ShardPlace(::foundation::core::Index<N> index, std::size_t first) noexcept
        : index_{index}, first_{first} {}

    friend class ParallelForRunner;

public:
    [[nodiscard]] constexpr ::foundation::core::Index<N> index() const noexcept { return index_; }
    [[nodiscard]] constexpr std::size_t first() const noexcept { return first_; }
};

// The gate of the parts (CtxRunsParts) holds even when N is one or the budget
// runs every shard inline, so the contract does not change shape with N or
// with the size of the work.  The choice between the arms happens at run
// time, and the parallel arm must be admissible.
// The ViewMut that a body actually receives carries the tag of its shard,
// which names the split that cut it, and that name is minted inside the
// call below, so no clause out here can spell it.  The probe therefore
// carries the tag of shard 0 with the Unsplit name, which stands for the
// shape of a shard rather than for one split's shard.  A body generic over
// its ViewMut satisfies the clause and the call; a body that spells the
// probe exactly satisfies the clause and then fails inside, which is the one
// case where the diagnostic lands in this header rather than at the call.
// The body takes the ViewMut by value: a body that takes it by reference
// does not satisfy the clause.  A region of const elements gives the View of
// its elements in place of the ViewMut (shard_run_t).  After the place, the
// body takes the run of each input of reads() (read_run_t).
template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename Body,
          typename... Inputs>
concept ParallelForCall = (N > 0) && ShardParts<Parts> && CtxRunsParts<Parts, Ctx>
                       && perm::CtxAdmitsPermission<Whole, Ctx> && (ReadInputBeside<Inputs, Whole> && ...)
                       && ::foundation::linear::LentNothrowCall<Body&, shard_run_t<T, ::fixy::Slice<Whole, 0, N>>,
                                                                ShardPlace<N>, read_run_t<Inputs> const&...>;

// The gate of mint_parallel_for: the call above, and a body that holds no
// linear value by value (HoldsNoLinearValue of foundation/Linear.h), because
// the loop calls copies of the body with no consume: each member or each shard has
// a copy of its own when the loop has more than one shard.
template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename Body,
          typename... Inputs>
concept CtxFitsParallelFor =
    ParallelForCall<N, Ctx, Parts, T, Whole, Brand, Body, Inputs...> && ::foundation::linear::HoldsNoLinearValue<Body>
    && (N == 1 || std::is_copy_constructible_v<Body>);

// The answer of one call of a loop to a body that can wait for a sibling (design note
// 4).  One thread can run two independent parts one after the other, so such a body never
// ends there.  Elements are the types of each element that the call lends.  When one of
// them gives the tag of Nondet, the body has it for each capture and each other element
// (rule 13 of foundation/Closure.h).
template <BodyCoupling Coupling, typename... Elements>
inline constexpr ::foundation::closure::SiblingWaits loop_waits =
    Coupling == BodyCoupling::WaitOnEachOther ? ::foundation::closure::SiblingWaits::Open
    : (::foundation::closure::detail::reaches_nondet(^^Elements) || ...)
        ? ::foundation::closure::SiblingWaits::RefusedWithNondet
        : ::foundation::closure::SiblingWaits::Refused;

// The policy of the body of the parallel loop over a region of the elements T
// (foundation/Closure.h): the workers run at the same time, and each copies the
// one body object for itself or for each of its shards.  The loop lends each body
// the run of its shard, which only this body writes (design note 6).  The shards
// of a region of const elements write no run.  Each shard calls a copy of its own of a
// body that can write its captures (shares_its_copy_), so no shard reads a borrow that
// a call of an earlier shard kept in the body.
template <typename T, ::foundation::closure::SiblingWaits Waits>
inline constexpr ::foundation::closure::DoorPolicy parallel_for_body_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::Omega,
    .stores = ::foundation::closure::BodyStores::Refused,
    .calls_one_object_concurrently = true,
    .lends_runs =
        std::is_const_v<T> ? ::foundation::closure::RunLoan::ReadOnly : ::foundation::closure::RunLoan::Exclusive,
    .waits = Waits,
};

// The policy of the body of a grain loop (design note 7): the policy of the
// body of mint_parallel_for over elements that are not const, and the bodies
// read the run argument of the loop through their ranges.
template <::foundation::closure::SiblingWaits Waits>
inline constexpr ::foundation::closure::DoorPolicy grain_loop_body_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::Omega,
    .stores = ::foundation::closure::BodyStores::Refused,
    .calls_one_object_concurrently = true,
    .lends_runs = ::foundation::closure::RunLoan::Exclusive,
    .read_runs = ::foundation::closure::ReadRuns::InRunArgument,
    .waits = Waits,
};

// The policy of the body of a loop of cuts (design note 8): the policy of the
// body of a grain loop, and the bodies read their runs through windows().
template <::foundation::closure::SiblingWaits Waits>
inline constexpr ::foundation::closure::DoorPolicy cut_loop_body_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::Omega,
    .stores = ::foundation::closure::BodyStores::Refused,
    .calls_one_object_concurrently = true,
    .lends_runs = ::foundation::closure::RunLoan::Exclusive,
    .read_runs = ::foundation::closure::ReadRuns::InWindows,
    .waits = Waits,
};

// Declared before the runner so that its friend declaration names this mint
// and nothing else.
template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs,
          typename Body>
    requires CtxFitsParallelFor<N, Ctx, Parts, T, Whole, Brand, Body, Inputs...>
[[nodiscard]] ::fixy::OwnedRegion<T, Whole, Brand>
mint_parallel_for(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                  ::fixy::OwnedRegion<T, Whole, Brand>&& region, Reads<Inputs...> inputs, Body body) noexcept;

// The count of the shards of a split at run time (mint_parallel_for_n): at
// least one.
struct ShardCountTag final {};
using ShardCount = ::foundation::core::Id<ShardCountTag, std::uint32_t>;

// The place of one shard of mint_parallel_for_n: its index among the shards of
// the call, and the position of its first element in the region.  Only the
// runner mints one.  Its type names the split of the call, which the scope
// brand of the call site gives.  So the place of a shard of one call site is
// no place of a shard of another call site.
template <::foundation::brand::IsBrand SplitName>
class [[nodiscard]] ShardSpot final {
    std::size_t index_ = 0;
    std::size_t first_ = 0;
    // The seal refuses each byte route, so only the runner builds a place.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr ShardSpot(std::size_t index, std::size_t first) noexcept : index_{index}, first_{first} {}

    friend class ParallelForRunner;

public:
    [[nodiscard]] constexpr std::size_t index() const noexcept { return index_; }
    [[nodiscard]] constexpr std::size_t first() const noexcept { return first_; }
};

namespace detail {

// The name of the split that the gate of mint_parallel_for_n reads: a shard
// of the call names a split that the call mints, which no clause out here can
// spell, so the probe names this one, as the gate of mint_parallel_for names
// the Unsplit name.
struct ShardProbe final {};

}  // namespace detail

// The call of mint_parallel_for_n: the call of mint_parallel_for with a count
// of shards at run time, and a body that takes the run of its shard, the
// ShardSpot of the shard and the run of each input of reads().
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename Body, typename... Inputs>
concept ParallelForNCall =
    ShardParts<Parts> && CtxRunsParts<Parts, Ctx> && perm::CtxAdmitsPermission<Whole, Ctx>
    && (ReadInputBeside<Inputs, Whole> && ...)
    && ::foundation::linear::LentNothrowCall<Body&, shard_run_t<T, detail::ShardProbe>, ShardSpot<detail::ShardProbe>,
                                             read_run_t<Inputs> const&...>;

// The gate of mint_parallel_for_n: the call above, and a body that holds no
// linear value by value and copies, because each span or each shard calls a copy
// of the body of its own, with no consume.
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename Body, typename... Inputs>
concept CtxFitsParallelForN = ParallelForNCall<Ctx, Parts, T, Whole, Brand, Body, Inputs...>
                           && ::foundation::linear::HoldsNoLinearValue<Body> && std::is_copy_constructible_v<Body>;

// Declared before the runner so that its friend declaration names this mint.
// The name of the split is the scope brand of the call, so the result goes
// through scope_result_t of foundation/core/ScopeMint.h.
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs, typename Body,
          ::foundation::brand::IsBrand SplitName = CRUCIBLE_SCOPE_BRAND>
    requires CtxFitsParallelForN<Ctx, Parts, T, Whole, Brand, Body, Inputs...>
[[nodiscard]] ::foundation::core::scope_result_t<SplitName, ::fixy::OwnedRegion<T, Whole, Brand>>
mint_parallel_for_n(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                    ::fixy::OwnedRegion<T, Whole, Brand>&& region, ShardCount shards, Reads<Inputs...> inputs,
                    Body body) noexcept;

// An output that a loop cuts at the units of its ranges (design notes 7 and
// 8): a ViewMut, the one writer of its run, a StridedViewMut of a static rank,
// the one writer of its elements, which the loop cuts on axis 0, or the
// CheckedSegments of foundation/core/Reduce.h, the one writer of the output of
// its segments, which the loop cuts at its segments.
template <class Out>
concept CutOutput = ::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::ViewMut>
                 || (::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::StridedViewMut>
                     && (Out::static_rank != ::foundation::core::dynamic_rank) && (Out::static_rank > 0))
                 || ::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::CheckedSegments>;

namespace detail {

// The part of a cut output that one range writes: a ViewMut of a dynamic
// extent, or a StridedViewMut of the type of the output.
template <class Out>
struct cut_part_ {
    using type = Out;
};

template <class T, ::foundation::brand::IsBrand Brand, std::size_t Extent>
struct cut_part_<::foundation::core::ViewMut<T, Brand, Extent>> {
    using type = ::foundation::core::ViewMut<T, Brand>;
};

template <class T, class Out>
struct cut_part_<::foundation::core::CheckedSegments<T, Out>> {
    using type = ::foundation::core::CheckedSegments<T, ::foundation::core::ViewMut<T, typename Out::brand_type>>;
};

// Which parts of a loop reach an element of a cut output (rule 14 of
// foundation/Closure.h).  One part writes each element of a ViewMut and of a
// StridedViewMut.  Each part of a CheckedSegments reads the whole run of the elements.
template <CutOutput Out>
inline constexpr ::foundation::closure::LentTo cut_elements_lent_to_ =
    ::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::CheckedSegments>
        ? ::foundation::closure::LentTo::EachBody
        : ::foundation::closure::LentTo::OneBody;

// The count of the units that the type of a cut output or of the slots states, or
// dynamic_extent.
template <class Out>
inline constexpr std::size_t stated_units_of_ = ::foundation::core::dynamic_extent;
template <class T, ::foundation::brand::IsBrand Brand, std::size_t Extent>
inline constexpr std::size_t stated_units_of_<::foundation::core::ViewMut<T, Brand, Extent>> = Extent;

// The count of the ranges that the type of the parts states, or kRangesAtRunTime.
template <class Parts>
inline constexpr std::uint32_t stated_ranges_of_ = kRangesAtRunTime;
template <std::uint32_t Count>
inline constexpr std::uint32_t stated_ranges_of_<WaitingRanges<Count>> = Count;

// True when the types state more waiting ranges than grains.  Outs are the views that
// hold one element for each grain: the slots of a grain loop, or the cut outputs of a
// loop of cuts.  dynamic_extent is the largest count, and kRangesAtRunTime is 0, so a
// count that the run gives refuses nothing here.
template <class Parts, class... Outs>
inline constexpr bool states_fewer_grains_ = ((stated_units_of_<Outs> < stated_ranges_of_<Parts>) || ...);

}  // namespace detail

// The part of a cut output that one range of a loop writes.
template <CutOutput Out>
using cut_part_t = typename detail::cut_part_<Out>::type;

// The outputs of one loop of the runner (design notes 7 and 8), which move
// into the loop.  The runner of the loop is the one reader of them.
template <class... Outs>
    requires(CutOutput<Outs> && ...)
class [[nodiscard]] Cuts final {
    ::foundation::core::Record<Outs...> outs_;

    friend class ParallelForRunner;

public:
    constexpr explicit Cuts(Outs&&... outs) noexcept : outs_{static_cast<Outs&&>(outs)...} {}
};

// The outputs of a loop, as an argument of the call of the loop (design notes
// 7 and 8).  Complexity: O(1).
template <class... Outs>
    requires(!std::is_lvalue_reference_v<Outs> && ...) && (CutOutput<Outs> && ...)
[[nodiscard]] constexpr Cuts<Outs...> cuts(Outs&&... outs) noexcept {
    return Cuts<Outs...>{static_cast<Outs&&>(outs)...};
}

// A named output binds to this twin, so the refusal gives its reason.
template <class... Outs>
    requires(std::is_lvalue_reference_v<Outs> || ...)
void cuts(Outs&&... outs) = delete("a loop is the one writer of each cut output: pass each output with std::move");

// An output that cuts() does not admit binds to this twin.
template <class... Outs>
    requires(!std::is_lvalue_reference_v<Outs> && ...) && (!(CutOutput<Outs> && ...))
void cuts(Outs&&... outs) = delete("cuts() admits a ViewMut, a StridedViewMut of a static rank and a CheckedSegments, "
                                   "which the loop cuts at the units of its ranges and lends part by part");

// An input that a loop of cuts reads part by part (design note 8): a
// StridedView of const elements of a static rank, which the loop cuts on axis
// 0.  Its element is Shareable, and it names no object past its own bytes, as
// an input of reads() does.
template <class In>
concept WindowInput = ::foundation::reflect::IsInstanceOf<In, ^^::foundation::core::StridedView>
                   && (In::static_rank != ::foundation::core::dynamic_rank) && (In::static_rank > 0)
                   && std::is_const_v<typename In::element_type> && detail::is_read_input_(^^In);

// The inputs of one loop of cuts (design note 8): a copy of each view.  The
// runner of the loop is the one reader of them.
template <class... Ins>
    requires(WindowInput<Ins> && ...)
class [[nodiscard]] Windows final {
    ::foundation::core::Record<Ins...> ins_;

    friend class ParallelForRunner;

public:
    constexpr explicit Windows(Ins const&... ins) noexcept : ins_{ins...} {}
};

// The inputs of a loop of cuts, as an argument of the call of the loop
// (design note 8).  Complexity: O(1).
template <class... Ins>
    requires(WindowInput<Ins> && ...)
[[nodiscard]] constexpr Windows<Ins...> windows(Ins const&... ins) noexcept {
    return Windows<Ins...>{ins...};
}

// An input that windows() does not admit binds to this twin.
template <class... Ins>
    requires(!(WindowInput<Ins> && ...))
void windows(Ins const&... ins) =
    delete("windows() admits a StridedView of const elements of a static rank, which the loop cuts on axis 0 as its "
           "outputs.  Its element is Shareable, it names no object past its own bytes, and no const door of it keeps a "
           "borrow, because a body could store a borrow of its own frame there.  Give the view() of a "
           "StridedViewMut");

namespace detail {

// The count of the units of a cut output (design note 8): the count of a
// ViewMut, the size of axis 0 of a StridedViewMut, or the count of the
// segments of a CheckedSegments.
template <CutOutput Out>
[[nodiscard]] constexpr std::size_t units_of_cut_(Out const& out) noexcept {
    if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::StridedViewMut>) {
        return out.size(::foundation::core::index<0>());
    } else if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::CheckedSegments>) {
        return out.count();
    } else {
        return out.size();
    }
}

// True when a run of const elements shares a byte with the run that a cut
// output writes (design note 8).  Complexity: O(rank).
template <class Run, CutOutput Out>
[[nodiscard]] bool shares_written_(Run const& run, Out const& out) noexcept {
    namespace core = ::foundation::core;
    if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^core::StridedViewMut>) {
        return core::shares_bytes(out.view(), run);
    } else if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^core::CheckedSegments>) {
        return core::shares_bytes(run, out.written());
    } else {
        return core::shares_bytes(run, core::View<typename Out::element_type const>{out.view()});
    }
}

// True when a cut output reads a run that shares a byte with the run that a
// cut output writes: the elements or the starts of a CheckedSegments.  A
// ViewMut and a StridedViewMut read no run of their own.  Complexity: O(1).
template <CutOutput Reader, CutOutput Out>
[[nodiscard]] bool reads_written_(Reader const& reader, Out const& out) noexcept {
    if constexpr (::foundation::reflect::IsInstanceOf<Reader, ^^::foundation::core::CheckedSegments>) {
        return shares_written_(reader.elements(), out) || shares_written_(reader.starts(), out);
    } else {
        static_cast<void>(reader);
        static_cast<void>(out);
        return false;
    }
}

// True when a window is the written view in place: the same element type,
// the same first element, the same sizes, and the same stride on each axis of
// more than one position.  Each index of the window then names the element
// that the same index of the written view names, so a part of the window
// holds only elements of the same part of the written view.  Complexity:
// O(rank).
template <class E, std::size_t Rank, class T, std::size_t OutRank>
[[nodiscard]] bool is_in_place_(::foundation::core::StridedView<E, Rank> const& window,
                                ::foundation::core::StridedView<T, OutRank> const& written) noexcept {
    namespace core = ::foundation::core;
    if constexpr (Rank != OutRank || !std::same_as<std::remove_const_t<E>, std::remove_const_t<T>>) {
        static_cast<void>(window);
        static_cast<void>(written);
        return false;
    } else {
        auto const& in = core::detail::strided_lanes_of_(window);
        auto const& out = core::detail::strided_lanes_of_(written);
        bool is_same = core::detail::strided_first_of_(window) == core::detail::strided_first_of_(written);
        for (std::size_t axis = 0; axis < Rank; ++axis) {
            is_same = is_same && in.sizes[axis] == out.sizes[axis]
                   && (out.sizes[axis] <= 1 || in.strides[axis] == out.strides[axis]);
        }
        return is_same;
    }
}

// True when a window shares a byte with a cut output and is not the output in
// place (design note 8).  Complexity: O(rank).
template <class In, CutOutput Out>
[[nodiscard]] bool meets_cut_output_(In const& window, Out const& out) noexcept {
    if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::StridedViewMut>) {
        auto const written = out.view();
        return ::foundation::core::shares_bytes(window, written) && !is_in_place_(window, written);
    } else if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^::foundation::core::CheckedSegments>) {
        return ::foundation::core::shares_bytes(window, out.written());
    } else {
        return ::foundation::core::shares_bytes(window,
                                                ::foundation::core::View<typename Out::element_type const>{out.view()});
    }
}

}  // namespace detail

// The call of a loop of cuts (design note 8): a context that runs the parts
// of the loop (CtxRunsParts), and a body that takes Pieces: the part of each
// cut output by value, and the part of each window by a const reference or by
// value.
template <typename Ctx, typename Parts, typename Body, typename... Pieces>
concept CutLoopCall = CtxRunsRanges<Parts, Ctx> && ::foundation::linear::LentNothrowCall<Body&, Pieces...>;

// The gate of for_each_cut: the call above, and a body that holds no linear
// value by value and copies, because a member of the loop calls a copy of the
// body for each span that it takes, with no consume.
template <typename Ctx, typename Parts, typename Body, typename... Pieces>
concept CtxFitsCutLoop = CutLoopCall<Ctx, Parts, Body, Pieces...> && ::foundation::linear::HoldsNoLinearValue<Body>
                      && std::is_copy_constructible_v<Body>;

// Declared before the runner so that its friend declaration names this door.
template <typename Ctx, typename Parts, typename... Outs, typename... Ins, typename Body>
    requires CtxFitsCutLoop<Ctx, Parts, Body, cut_part_t<Outs>..., Ins const&...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
for_each_cut(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget, ::foundation::core::GrainPlan<1> plan,
             Cuts<Outs...> outputs, Windows<Ins...> inputs, Body body) noexcept;

// A body of a Run plan: it takes the range of its grains, which writes their
// slots, and the part of each cut output beside it.
template <std::size_t Grain, class T, class SlotBrand, class Body, class... Outs>
concept RunGrainBody =
    ::foundation::linear::LentNothrowCall<Body&,
                                          ::foundation::core::GrainRange<::foundation::core::GrainInputs::Run, Grain, T,
                                                                         ::foundation::core::ViewMut<T, SlotBrand>>,
                                          cut_part_t<Outs>...>;

// A body of a RunAndCarries plan with the cut output Out of the elements T: it
// takes the range of its grains, which reads the slots of its grains as their
// carries and writes the part of the output.
template <std::size_t Grain, class T, class Body, class Out>
concept ScanGrainBody =
    std::same_as<typename Out::element_type, T>
    && ::foundation::linear::LentNothrowCall<
        Body&,
        ::foundation::core::GrainRange<::foundation::core::GrainInputs::RunAndCarries, Grain, T, cut_part_t<Out>>>;

// The call of a grain loop (design note 7): a context that runs the parts of
// the loop (CtxRunsParts), and a body that takes the range of its kind by
// value.  A Run plan takes any count of cut outputs, and a RunAndCarries plan
// takes one, the output of the scan.  Each cut output is a ViewMut.  A plan
// of two runs (RunPair) has no loop, because the loop takes one run.
template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
          typename SlotBrand, typename Body, typename... Outs>
concept GrainLoopCall =
    CtxRunsRanges<Parts, Ctx> && (::foundation::reflect::IsInstanceOf<Outs, ^^::foundation::core::ViewMut> && ...)
    && ((Inputs == ::foundation::core::GrainInputs::Run && RunGrainBody<Grain, T, SlotBrand, Body, Outs...>)
        || (Inputs == ::foundation::core::GrainInputs::RunAndCarries && sizeof...(Outs) == 1
            && (ScanGrainBody<Grain, T, Body, Outs> && ...)));

// The gate of for_each_grain_range: the call above, and a body that holds no
// linear value by value and copies, because a member of the loop calls a copy
// of the body for each span that it takes, with no consume.
template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
          typename SlotBrand, typename Body, typename... Outs>
concept CtxFitsGrainLoop = GrainLoopCall<Inputs, Grain, Ctx, Parts, T, SlotBrand, Body, Outs...>
                        && ::foundation::linear::HoldsNoLinearValue<Body> && std::is_copy_constructible_v<Body>;

// Declared before the runner so that its friend declaration names this door.
template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
          typename SlotBrand, std::size_t SlotExtent, typename... Outs, typename Body>
    requires CtxFitsGrainLoop<Inputs, Grain, Ctx, Parts, T, SlotBrand, Body, Outs...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError> for_each_grain_range(
    Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget, ::foundation::core::GrainPlan<Grain> plan,
    std::type_identity_t<::foundation::core::View<T const>> run,
    ::foundation::core::ViewMut<T, SlotBrand, SlotExtent> slots, Cuts<Outs...> outputs, Body body) noexcept;

// The work of mint_parallel_for and of the two loops.  run_on_workers_ is the
// fan-out: `threads` workers, and each worker runs the frame of each part
// whose index is its own modulo `threads`.  Each part then has exactly one
// worker.  A worker of independent parts is a grain of one host.run, and a
// worker of waiting parts is a thread that the door of fixy/os/ThreadTasks.h
// starts.  The run and the door each return only after every worker ended,
// so every body has returned before the member does, and the Record of the
// shards is whole again for the rebuild of split_in.
//
// The fan-out is the work of the doors, so only the doors may reach it.  The
// members are private and static, the three doors are the only friends, and
// the class is final and cannot be built.  The fan-out of waiting parts also
// asks for the background effect itself, so the check stands where the
// threads start.  A free function in a detail namespace is not a place for
// this fan-out, because any translation unit can call it with no context at
// all.
class ParallelForRunner final : ::foundation::NoObject<ParallelForRunner> {
    template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand,
              typename... Inputs, typename Body>
        requires CtxFitsParallelFor<N, Ctx, Parts, T, Whole, Brand, Body, Inputs...>
    friend ::fixy::OwnedRegion<T, Whole, Brand>
    mint_parallel_for(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                      ::fixy::OwnedRegion<T, Whole, Brand>&& region, Reads<Inputs...> inputs, Body body) noexcept;

    template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs,
              typename Body, ::foundation::brand::IsBrand SplitName>
        requires CtxFitsParallelForN<Ctx, Parts, T, Whole, Brand, Body, Inputs...>
    friend ::foundation::core::scope_result_t<SplitName, ::fixy::OwnedRegion<T, Whole, Brand>>
    mint_parallel_for_n(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                        ::fixy::OwnedRegion<T, Whole, Brand>&& region, ShardCount shards, Reads<Inputs...> inputs,
                        Body body) noexcept;

    template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
              typename SlotBrand, std::size_t SlotExtent, typename... Outs, typename Body>
        requires CtxFitsGrainLoop<Inputs, Grain, Ctx, Parts, T, SlotBrand, Body, Outs...>
    friend ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError> for_each_grain_range(
        Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget, ::foundation::core::GrainPlan<Grain> plan,
        std::type_identity_t<::foundation::core::View<T const>> run,
        ::foundation::core::ViewMut<T, SlotBrand, SlotExtent> slots, Cuts<Outs...> outputs, Body body) noexcept;

    template <typename Ctx, typename Parts, typename... Outs, typename... Ins, typename Body>
        requires CtxFitsCutLoop<Ctx, Parts, Body, cut_part_t<Outs>..., Ins const&...>
    friend ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
    for_each_cut(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                 ::foundation::core::GrainPlan<1> plan, Cuts<Outs...> outputs, Windows<Ins...> inputs,
                 Body body) noexcept;

    // What one worker reads: the state of its loop, and the place of the
    // worker.  The frames and the state live in the frame of the loop, which
    // waits in the door until every worker has joined.  The workers read a
    // frame through a reference to const at the same time, and through it
    // each worker writes only the parts whose index is its own modulo the
    // count of the workers: the split cut the parts out of one run, so no two
    // workers write one byte (design note 3).  So the frame states
    // shareable{} (foundation/Transfer.h), as the grains of a host read it.
    template <typename Loop>
    struct[[= ::foundation::transfer::shareable{}]] worker_frame_ {
        Loop const* loop = nullptr;
        std::size_t worker = 0;
        std::size_t threads = 1;
    };

    // The run of each shard of a split.
    template <typename Shards>
    struct shard_runs_;
    template <typename... Shards>
    struct shard_runs_<::foundation::core::Record<Shards...>> {
        using type = ::foundation::core::Record<::foundation::core::View<typename Shards::value_type>...>;
    };
    template <typename Shards>
    using shard_runs_t = typename shard_runs_<Shards>::type;

    // The body that a member of a loop gives to its shards: a copy in the frame of
    // the member when they share it (shares_its_copy_), and else the body of the
    // loop, which each shard copies.  A copy, because a write of an element could
    // change the body of the loop as far as the compiler sees, so it would read each
    // capture again after each element.
    template <typename Body>
    using member_body_t = std::conditional_t<detail::shares_its_copy_(^^Body), std::remove_const_t<Body> const, Body&>;

    // The body that one shard calls: the shared one, or a copy of its own.  So no
    // shard reads what a shard before it left in the body, such as a borrow of its
    // frame.  Only the one shard of a loop can have a body that does not copy, and
    // it calls the body itself.
    template <typename Body>
    using shard_body_t =
        std::conditional_t<detail::shares_its_copy_(^^Body), std::remove_const_t<Body> const&,
                           std::conditional_t<std::is_copy_constructible_v<Body>, std::remove_const_t<Body>, Body&>>;

    // The state of a loop of mint_parallel_for: the run of each shard, the runs
    // of the inputs, and the body.  The shards stay in the frame of the split,
    // and the state names no region, so the closures of the runner reach no
    // region that they could write.
    template <typename Shards, typename Runs, typename Body>
    struct shard_loop_ {
        shard_runs_t<Shards> shards{};
        Runs const* runs = nullptr;
        Body const* body = nullptr;
    };

    // Refuses a region whose elements two shards could share (design note 6).
    template <typename T>
    static void check_elements_() noexcept {
        static_assert(detail::is_shard_element_(^^T),
                      "mint_parallel_for: the elements of a shard go to the thread of the shard, and a second shard "
                      "runs at the same time.  The element of the region is not SendableBeside, or the element of a "
                      "region of const elements is not Shareable: it holds a borrow of a plain object or a part of "
                      "one thread, so two shards could write one object.  Give the loop a region of values that own "
                      "their parts");
        static_assert(detail::refuse_borrow_element_(^^T, "mint_parallel_for"));
    }

    // The loop doors, whose names the refusal of an element gives.
    enum class LoopDoor : std::uint8_t {
        ParallelFor = 0,
        ParallelForN = 1,
        GrainRange = 2,
        Cut = 3,
    };
    [[nodiscard]] static consteval ::foundation::core::TextView name_of_(LoopDoor door) noexcept {
        switch (door) {
            case LoopDoor::ParallelFor:
                return "mint_parallel_for";
            case LoopDoor::ParallelForN:
                return "mint_parallel_for_n";
            case LoopDoor::GrainRange:
                return "for_each_grain_range";
            case LoopDoor::Cut:
                return "for_each_cut";
            default:
                return "a parallel loop";
        }
    }

    // Refuses the elements through which two independent parts reach one object that two
    // threads can write (rule 14 of foundation/Closure.h).  Waits is the answer of the call
    // (loop_waits), and Bodies tells which parts reach an element.  The assertion stands in
    // a function of its own, so a refused element gives no second error.
    template <LoopDoor Door, ::foundation::closure::SiblingWaits Waits, typename Body,
              ::foundation::closure::LentTo Bodies, typename Element>
    static void check_lent_element_() noexcept {
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_lent_element(^^Element, Bodies, ^^Body, Waits, name_of_(Door));
        static_assert(verdict.is_admitted(), verdict);
    }
    template <LoopDoor Door, ::foundation::closure::SiblingWaits Waits, typename Body, typename... Elements>
    static void check_written_elements_() noexcept {
        (check_lent_element_<Door, Waits, Body, ::foundation::closure::LentTo::OneBody, Elements>(), ...);
        check_reader_<Door, Waits, Body, ::foundation::closure::LentTo::EachBody, Body, Elements...>();
        (check_reader_<Door, Waits, Body, ::foundation::closure::LentTo::OneBody, Elements, Elements...>(), ...);
    }
    // Written holds the elements that one part writes, as a Pack.
    template <LoopDoor Door, ::foundation::closure::SiblingWaits Waits, typename Body, typename Written,
              typename... Elements>
    static void check_read_elements_() noexcept {
        (check_lent_element_<Door, Waits, Body, ::foundation::closure::LentTo::EachBody, Elements>(), ...);
        [&]<typename... Outs>(::foundation::reflect::Pack<Outs...>) {
            (check_reader_<Door, Waits, Body, ::foundation::closure::LentTo::EachBody, Elements, Outs...>(), ...);
        }(Written{});
    }
    // Refuses each written element that holds an object that two threads can write, when
    // the reader leads to such an object too (rule 14 of foundation/Closure.h).
    template <LoopDoor Door, ::foundation::closure::SiblingWaits Waits, typename Body,
              ::foundation::closure::LentTo Bodies, typename Reader, typename... Written>
    static void check_reader_() noexcept {
        (check_written_beside_<Door, Waits, Body, Bodies, Reader, Written>(), ...);
    }
    template <LoopDoor Door, ::foundation::closure::SiblingWaits Waits, typename Body,
              ::foundation::closure::LentTo Bodies, typename Reader, typename Written>
    static void check_written_beside_() noexcept {
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_written_element(^^Written, ^^Reader, Bodies, ^^Body, Waits, name_of_(Door));
        static_assert(verdict.is_admitted(), verdict);
    }

    // Refuses a body that the policy of the loop refuses, with the message of
    // the verdict.  The assertion stands in a function of its own, so a refused
    // body gives no second error in the function that splits the region.
    template <typename T, ::foundation::closure::SiblingWaits Waits, typename Body>
    static void check_body_() noexcept {
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_closure(^^Body, parallel_for_body_policy<T, Waits>, "mint_parallel_for");
        static_assert(verdict.is_admitted(), verdict);
    }

    // The runs of the inputs, in their order (design note 6).  The runner
    // reads each input here, so an input that a door consumed gives an empty
    // run.
    template <typename... Inputs, std::size_t... Is>
    [[nodiscard]] static ::foundation::core::Record<read_run_t<Inputs>...>
    open_inputs_(Reads<Inputs...> const& inputs, std::index_sequence<Is...> /*positions*/) noexcept {
        return ::foundation::core::Record<read_run_t<Inputs>...>{
            detail::run_of_input_(static_cast<detail::ReadSlot<Is, Inputs> const&>(inputs.slots_).input_)...};
    }

    [[noreturn]] CRUCIBLE_COLD static void refuse_shared_input_(std::size_t position) noexcept {
        ::foundation::core::fatal(
            "mint_parallel_for: the input {} of reads() shares a byte with the region that the shards write", position);
    }

    // Ends the process when the run of the input at position shares a byte
    // with the region (design note 6).  A region of another tag shares none,
    // by its type.  Complexity: O(1), and O(rank) for a strided input.
    template <typename Input, typename T>
    static void check_input_apart_(read_run_t<Input> const& run, ::foundation::core::View<T> written,
                                   std::size_t position) noexcept {
        if constexpr (!::fixy::IsOwnedRegion<Input>) {
            static_assert(detail::holds_its_objects_(^^T),
                          "mint_parallel_for: an input of reads() takes a compare of bytes with the region, and an "
                          "element of the region names an object past its own bytes, so a shard can write a byte that "
                          "the compare does not see.  Give the loop a region of values, or inputs that are regions "
                          "of another tag");
            if (::foundation::core::shares_bytes(run, written)) [[unlikely]] {
                refuse_shared_input_(position);
            }
        }
    }

    // The compare of each input.  The shards of a region of const elements
    // write no byte, so its inputs take no compare.  Complexity: O(1) for each
    // input, and O(rank) for a strided input.
    template <typename Element, typename... Inputs, std::size_t... Is>
    static void check_inputs_apart_([[maybe_unused]] ::foundation::core::Record<read_run_t<Inputs>...> const& runs,
                                    [[maybe_unused]] ::foundation::core::View<Element const> written,
                                    std::index_sequence<Is...> /*positions*/) noexcept {
        if constexpr (!std::is_const_v<Element>) {
            (check_input_apart_<Inputs>(runs.at(::foundation::core::index<Is>()), written, Is), ...);
        }
    }

    // The run of each shard, through the key of the frame.  Complexity: O(N).
    template <typename Shards, std::size_t... Is>
    [[nodiscard]] static shard_runs_t<Shards> open_shards_(Shards& shards,
                                                           std::index_sequence<Is...> /*shards*/) noexcept {
        return shard_runs_t<Shards>{frame_run_(::foundation::core::ParallelForFrameKeyDoor::key_(),
                                               shards.at(::foundation::core::index<Is>()))...};
    }

    // The address of the first element of the region that the split cut, as a
    // word: the first element of shard 0, which starts at the position zero of
    // the region.  No body reaches a shard, so no shard moves while the bodies
    // run.
    template <typename ShardRuns>
    [[nodiscard]] static __UINTPTR_TYPE__ first_of_whole_(ShardRuns const& shards) noexcept {
        return __builtin_bit_cast(__UINTPTR_TYPE__, first_of_(::foundation::core::detail::BaseLayerRead{},
                                                              shards.at(::foundation::core::index<0>())));
    }

    // The frame of shard I (design note 3): body gets the ViewMut of the
    // elements of the shard, with the tag of the shard as its brand, the
    // place of the shard among the N shards, and the run of each input.  The
    // split cut each shard out of one run, so the position of the shard is the
    // distance of its first element from the first element of the whole.  A
    // shard of const elements gives the View of its elements (shard_run_t).
    // The shard stays in the Record of the split, and only this frame lends its
    // run.  Complexity: O(1), one copy of a body that the shards do not share, and
    // the cost of body.
    template <std::size_t I, std::size_t N, typename Shards, typename Body, typename... Runs>
    static void run_shard_(shard_runs_t<Shards> const& shards, Body& source, __UINTPTR_TYPE__ whole_first,
                           Runs const&... inputs) noexcept {
        shard_body_t<Body> body = source;
        using Shard = std::remove_cvref_t<decltype(std::declval<Shards&>().at(::foundation::core::index<I>()))>;
        using Element = typename Shard::value_type;
        ::foundation::core::View<Element> const run = shards.at(::foundation::core::index<I>());
        __UINTPTR_TYPE__ const first =
            __builtin_bit_cast(__UINTPTR_TYPE__, first_of_(::foundation::core::detail::BaseLayerRead{}, run));
        ShardPlace<N> const place{::foundation::core::index<I>(), (first - whole_first) / sizeof(Element)};
        if constexpr (std::is_const_v<Element>) {
            static_cast<void>(::foundation::linear::call_lent(body, run, place, inputs...));
        } else {
            static_cast<void>(
                ::foundation::linear::call_lent(body,
                                                ::foundation::core::ViewMut<Element, typename Shard::tag_type>{
                                                    ::foundation::core::ParallelForFrameKeyDoor::key_(), run},
                                                place, inputs...));
        }
    }

    // Runs on the thread of one worker of mint_parallel_for.  The worker
    // copies the runs of the inputs, so each thread reads the runs from its own
    // frame, and it runs each shard whose index is its own modulo the thread
    // count, on the body of the member (member_body_t).  A body takes a run by
    // value or by a const reference.
    template <typename Shards, typename Runs, typename Body, std::size_t... Is>
    static void run_worker_(worker_frame_<shard_loop_<Shards, Runs, Body>> const& frame) noexcept {
        shard_loop_<Shards, Runs, Body> const& loop = *frame.loop;
        __UINTPTR_TYPE__ const whole_first = first_of_whole_(loop.shards);
        auto const [... inputs] = *loop.runs;
        member_body_t<Body const> body = *loop.body;
        ((Is % frame.threads == frame.worker
              ? run_shard_<Is, sizeof...(Is), Shards>(loop.shards, body, whole_first, inputs...)
              : static_cast<void>(0)),
         ...);
    }

    // The entry of the thread of one worker: the work of its loop, at the
    // place of the worker in its frame.
    template <typename Loop, auto Work>
    CRUCIBLE_INLINE static void enter_worker_(worker_frame_<Loop> const& frame) noexcept {
        Work(frame);
    }

    // Starts `threads` workers of a loop of Parts parts with the options, and
    // joins each one before it returns.  Each worker runs Work on the state of
    // the loop.  The error of the door when a worker did not start, and then
    // no part ran (the errors of fixy/os/ThreadTasks.h).
    template <std::size_t Parts, auto Work, typename Ctx, typename Loop>
        requires eff::CtxOwnsAllOf<Ctx, eff::Effect::Bg, eff::Effect::Alloc>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    run_workers_(Ctx const& ctx, Loop const& loop, std::size_t threads,
                 ::fixy::thread::ThreadOptions const& options) noexcept {
        std::array<worker_frame_<Loop>, Parts> frames{};
        ::fixy::thread::detail::thread_task tasks[Parts]{};
        // The caller gives at most one thread for each part, so the window of
        // the started tasks fits the array, and the loop writes inside it.
        ::foundation::core::View<::fixy::thread::detail::thread_task> const started =
            ::foundation::core::detail::view_of_array_(tasks).window(0, threads).expect("the threads fit the tasks");
        for (std::size_t worker = 0; worker < threads; ++worker) {
            frames[worker] = worker_frame_<Loop>{&loop, worker, threads};
            // A task does not copy, so the loop writes the work of its task.
            tasks[worker].work = ::foundation::core::ErasedCall::of<&enter_worker_<Loop, Work>>(frames[worker]);
        }
        return ::fixy::thread::detail::run_thread_tasks(started, options,
                                                        eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx));
    }

    // The work of one worker of the shards of mint_parallel_for.
    template <typename Shards, typename Runs, typename Body, std::size_t... Is>
    [[nodiscard]] static consteval auto choose_shard_work_(std::index_sequence<Is...> /*shards*/) noexcept {
        return &run_worker_<Shards, Runs, Body, Is...>;
    }

    // Runs each shard on the calling thread, in shard order, on the body of the one
    // member (member_body_t).
    template <typename Shards, typename Runs, typename Body, std::size_t... Is>
    static void run_inline_(shard_runs_t<Shards> const& shards, Runs const& runs, Body& body,
                            std::index_sequence<Is...>) noexcept {
        __UINTPTR_TYPE__ const whole_first = first_of_whole_(shards);
        auto const& [... inputs] = runs;
        member_body_t<Body> member_body = body;
        (run_shard_<Is, sizeof...(Is), Shards>(shards, member_body, whole_first, inputs...), ...);
    }

    // Runs the work of one thread for each range of a shape as one grain each of
    // one run on the host, in the order of the shape (design note 4).  Grain w
    // runs Work on the frame of worker w, so it runs each part whose index is w
    // modulo the threads, on the body of one member, as a thread of the thread
    // door does.  The grains read the frame of worker 0 through a reference to const,
    // and the run returns only after each grain ended, so the frame outlives
    // each grain.
    template <auto Work, typename Ctx, typename Parts, typename Loop>
    static void run_on_host_(Ctx const& ctx, Parts const& parts, Loop const& loop,
                             ::fixy::concurrent::CallShape shape) noexcept {
        using Worker = typename Parts::Worker;
        worker_frame_<Loop> const base{&loop, 0, shape.most_ranges.raw()};
        bool const has_run = parts.run(ctx, [&base, shape](Worker& caller) noexcept {
            ::fixy::concurrent::TaskScope scope{};
            // Grain w is the work of worker w of the loop.
            auto const work = [&base](Worker& /*worker*/, ::fixy::concurrent::GrainSpan span) noexcept {
                for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain) {
                    worker_frame_<Loop> frame = base;
                    frame.worker = grain;
                    Work(frame);
                }
            };
            return caller
                .for_each_span(scope, ::foundation::core::GrainPlan<1>{::foundation::core::ElementCount{base.threads}},
                               shape, work)
                .is_ok();
        });
        CRUCIBLE_FATAL_INVARIANT(has_run);
    }

    // Runs the N parts of one loop on workers, and gives true when the
    // workers ran each part (design notes 4 and 5).  Each worker runs Work on
    // the state of the loop.  A loop of one part does not come here: it has no
    // other part to wait on, so it runs on the calling thread.
    // Waiting parts get one thread each, for each budget and each host, and a
    // door that starts no worker of theirs ends the process with the text
    // refusal.  Independent parts run on the workers of the host of the parts,
    // and a sequential decision gives false.  The caller then runs each part
    // on the calling thread.
    template <std::size_t N, auto Work, typename Ctx, typename Parts, typename Loop>
    [[nodiscard]] static bool run_on_workers_(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                                              Loop const& loop, ::foundation::core::Fmt<> refusal) noexcept {
        if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
            std::size_t const threads = parallel_for_threads_on_this_host(Parts::coupling, budget, N);
            run_workers_<N, Work>(ctx, loop, threads, thread_options_for(parts.options(), budget)).expect(refusal);
            return true;
        } else {
            static_cast<void>(refusal);
            ::fixy::concurrent::CallShape const shape = ::fixy::concurrent::ParallelismRule::shape_loop(budget, N);
            if (shape.most_ranges.raw() <= 1) return false;
            run_on_host_<Work>(ctx, parts, loop, shape);
            return true;
        }
    }

    // The body of the mint.  The parts give the workers.
    template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand,
              typename... Inputs, typename Body>
        requires CtxFitsParallelFor<N, Ctx, Parts, T, Whole, Brand, Body, Inputs...>
    [[nodiscard]] static ::fixy::OwnedRegion<T, Whole, Brand>
    run_(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
         ::fixy::OwnedRegion<T, Whole, Brand>&& region, Reads<Inputs...> const& inputs, Body& body) noexcept {
        check_elements_<T>();
        constexpr ::foundation::closure::SiblingWaits waits =
            loop_waits<Parts::coupling, T, typename read_run_t<Inputs>::element_type...>;
        check_body_<T, waits, Body>();
        check_written_elements_<LoopDoor::ParallelFor, waits, Body, T>();
        check_read_elements_<LoopDoor::ParallelFor, waits, Body, ::foundation::reflect::Pack<T>,
                             typename read_run_t<Inputs>::element_type...>();
        auto const runs = open_inputs_(inputs, std::index_sequence_for<Inputs...>{});
        check_inputs_apart_<T, Inputs...>(runs, ::fixy::mint_borrowed(region), std::index_sequence_for<Inputs...>{});
        using Runs = std::remove_cvref_t<decltype(runs)>;
        // The assertions of check_elements_ and check_body_ are the one refusal
        // of an element that two shards could share or that can keep a borrow,
        // and of a body that keeps one, so the split stays out of such a build.
        if constexpr (!detail::is_shard_element_(^^T) || detail::can_keep_borrow_(^^T)
                      || !::foundation::closure::check_closure(^^Body, parallel_for_body_policy<T, waits>,
                                                               "mint_parallel_for")
                              .is_admitted()) {
            return std::move(region);
        } else {
            // Design note 3: the frame door of the split gives the body the
            // shards of its own split, and it rebuilds the parent from the
            // shards that the body gives back.  The workers end before the body
            // returns, so each shard is back in the Record of the body.  The
            // body states its result, so the gate of the door reads no line of
            // it, and a refusal of the body comes from its own assertion.  It
            // reaches a body that copies through a reference to const, so the
            // store gate of the door admits a View that the body owns.
            using Lent = std::conditional_t<std::is_copy_constructible_v<Body>, Body const, Body>;
            return ::fixy::split_in<N>(
                std::move(region),
                [&ctx, &parts, budget, &runs,
                 &lent = static_cast<Lent&>(body)](auto shards) noexcept -> decltype(shards) {
                    using Shards = decltype(shards);
                    shard_loop_<Shards, Runs, Body> const loop{open_shards_(shards, std::make_index_sequence<N>{}),
                                                               &runs, &lent};
                    bool have_workers_run = false;
                    if constexpr (N > 1) {
                        have_workers_run =
                            run_on_workers_<N, choose_shard_work_<Shards, Runs, Body>(std::make_index_sequence<N>{})>(
                                ctx, parts, budget, loop,
                                "mint_parallel_for: no worker of the shards started.  The shards wait on each other, "
                                "so they cannot run one after another on the calling thread");
                    }
                    if (!have_workers_run) {
                        run_inline_<Shards>(loop.shards, runs, lent, std::make_index_sequence<N>{});
                    }
                    return shards;
                });
        }
    }

    // The state of a loop of mint_parallel_for_n: the run of the region, the
    // count of its shards, as grains of one shard each, the runs of the
    // inputs, and the body.  It lives in the frame of run_n_, which waits
    // until each span ended.  Shard s holds the elements [shard_start(n,
    // shards, s), shard_start(n, shards, s + 1)), and the words of the ranges
    // give each shard to one span, so no two members write one element.  So
    // the state states shareable{}, as the state of a grain loop does.  The
    // state names the brand of the split, so the store walk reads its type
    // arguments as targets.  The runner gives a const Body and const Runs, because
    // each span only copies the one and only reads the other.  Coupling is the
    // coupling of the parts.
    template <class T, class SplitName, class Body, class Runs, BodyCoupling Coupling>
    struct[[= ::foundation::transfer::shareable{}]] shard_span_loop_ {
        ::foundation::core::View<T> run{};
        std::size_t grains = 0;
        Runs const* runs = nullptr;
        Body const* body = nullptr;
    };

    // The shards [first, end) of a loop of mint_parallel_for_n: for each shard
    // of the span, the body gets the run of the shard, as a ViewMut with the name
    // of the split as its brand, through the key of its frame, beside the
    // ShardSpot of the shard and the run of each input.  The body is the one of
    // the span or a copy for the shard (member_body_t, shard_body_t).  An
    // independent shard of no element gets no call.  A waiting one gets its call
    // with an empty run, because a sibling can wait for it.  A span of no shard
    // makes no copy.  Complexity: O(end - first), one copy of a body that the
    // shards share or one for each shard, and the cost of each body.
    template <class T, class SplitName, class Body, class Runs, BodyCoupling Coupling>
    static void run_span_(shard_span_loop_<T, SplitName, Body, Runs, Coupling> const& loop, std::size_t first,
                          std::size_t end) noexcept {
        namespace core = ::foundation::core;
        if (first == end) return;
        auto const& [... inputs] = *loop.runs;
        member_body_t<Body> member_body = *loop.body;
        std::size_t const elements = loop.run.size();
        for (std::size_t shard = first; shard < end; ++shard) {
            std::size_t const begin = core::shard_start(elements, loop.grains, shard);
            std::size_t const stop = core::shard_start(elements, loop.grains, shard + 1);
            if (Coupling == BodyCoupling::Independent && begin == stop) continue;
            core::View<T> const part = span_window_(loop.run, begin, stop);
            ShardSpot<SplitName> const spot{shard, begin};
            shard_body_t<Body> body = member_body;
            if constexpr (std::is_const_v<T>) {
                static_cast<void>(::foundation::linear::call_lent(body, part, spot, inputs...));
            } else {
                static_cast<void>(::foundation::linear::call_lent(
                    body, core::ViewMut<T, SplitName>{core::ParallelForFrameKeyDoor::key_(), part}, spot, inputs...));
            }
        }
    }

    // The body of mint_parallel_for_n.  The checks of the elements, of the
    // body and of the inputs are those of mint_parallel_for.  The region keeps
    // its permission for the call, and the runner reads its run through the key
    // of its frame and lends the run of each shard to one body.  Independent
    // parts and the budget give the count of the ranges of the shards, as for
    // a grain loop (design note 7).  Waiting parts start one thread for each
    // shard.  The region comes back whole after each span ended.
    template <typename SplitName, typename Ctx, typename Parts, typename T, typename Whole, typename Brand,
              typename... Inputs, typename Body>
    [[nodiscard]] static ::fixy::OwnedRegion<T, Whole, Brand>
    run_n_(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
           ::fixy::OwnedRegion<T, Whole, Brand>&& region, ShardCount shards, Reads<Inputs...> const& inputs,
           Body& body) noexcept {
        CRUCIBLE_PRE(shards.raw() >= 1);
        // Shards that wait on each other each take a thread of their own.  Two
        // shards on one thread never end, so a count past the most threads of a
        // loop ends the process before a shard runs.
        if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
            CRUCIBLE_PRE(shards.raw() <= ::fixy::concurrent::parallelism_rule_detail::kMaxFactor);
        }
        check_elements_<T>();
        constexpr ::foundation::closure::SiblingWaits waits =
            loop_waits<Parts::coupling, T, typename read_run_t<Inputs>::element_type...>;
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_closure(^^Body, parallel_for_body_policy<T, waits>, "mint_parallel_for_n");
        static_assert(verdict.is_admitted(), verdict);
        check_written_elements_<LoopDoor::ParallelForN, waits, Body, T>();
        check_read_elements_<LoopDoor::ParallelForN, waits, Body, ::foundation::reflect::Pack<T>,
                             typename read_run_t<Inputs>::element_type...>();
        auto const runs = open_inputs_(inputs, std::index_sequence_for<Inputs...>{});
        check_inputs_apart_<T, Inputs...>(runs, ::fixy::mint_borrowed(region), std::index_sequence_for<Inputs...>{});
        using Runs = std::remove_reference_t<decltype(runs)>;
        if constexpr (detail::is_shard_element_(^^T) && !detail::can_keep_borrow_(^^T) && verdict.is_admitted()) {
            using Loop = shard_span_loop_<T, SplitName, Body const, Runs, Parts::coupling>;
            Loop const loop{
                .run = frame_run_(::foundation::core::ParallelForFrameKeyDoor::key_(), region),
                .grains = shards.raw(),
                .runs = &runs,
                .body = &body,
            };
            if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
                // One thread for each shard, also for one shard, so a shard
                // never runs on the calling thread beside the caller.
                run_workers_<::fixy::concurrent::parallelism_rule_detail::kMaxFactor, &run_waiting_range_<Loop>>(
                    ctx, loop, shards.raw(), thread_options_for(parts.options(), budget))
                    .expect("mint_parallel_for_n: no thread of the shards started.  The shards wait on each other, "
                            "so they cannot run one after another on the calling thread");
            } else {
                ::fixy::concurrent::CallShape const shape = shape_loop_of(parts, budget, shards.raw());
                if (shape.most_ranges.raw() <= 1) {
                    run_span_(loop, 0, shards.raw());
                } else {
                    run_spans_on_host_(ctx, parts, loop, shape);
                }
            }
        }
        return std::move(region);
    }

    // The state of a grain loop (design note 7): the run, the count of its
    // grains and of its units, the run of the slots and the run of each cut
    // output, and the body.  It lives in the frame of run_grains_, which waits
    // until each span ended.  The members of the loop read it through a
    // reference to const at the same time, and through it each member writes
    // only the slots and the outputs of the grains of the spans that it took.
    // The words of the ranges give each grain to one take
    // (fixy/concurrent/RangeCall.h), and a waiting part runs one range, so no
    // two members write one element.  So the state states shareable{}
    // (foundation/Transfer.h), as the grains of a host read it.  The state names
    // the brand of the slots, so the store walk reads its type arguments as
    // targets.  The runner gives a const Body, because each span only copies it.
    template <::foundation::core::GrainInputs Inputs, std::size_t Grain, class T, class SlotBrand, class Body,
              class... Outs>
    struct[[= ::foundation::transfer::shareable{}]] span_loop_ {
        using element_type = T;
        using body_type = Body;

        ::foundation::core::View<T const> run{};
        std::size_t grains = 0;
        std::size_t units = 0;
        ::foundation::core::View<T> slots{};
        ::foundation::core::Record<::foundation::core::View<typename Outs::element_type>...> outs{};
        Body const* body = nullptr;
    };

    // The run of a cut output that the state of a loop of cuts keeps: the View
    // of the elements of a ViewMut, the plain view of a StridedViewMut, or the
    // parts of checked segments (design note 8).
    template <class Out>
    struct kept_run_ {
        using type = ::foundation::core::FrameSegments<typename Out::element_type>;
    };
    template <class U, ::foundation::brand::IsBrand Brand, std::size_t Extent>
    struct kept_run_<::foundation::core::ViewMut<U, Brand, Extent>> {
        using type = ::foundation::core::View<U>;
    };
    template <class U, std::size_t Rank, class Brand>
    struct kept_run_<::foundation::core::StridedViewMut<U, Rank, Brand>> {
        using type = ::foundation::core::StridedView<U, Rank>;
    };
    template <class Out>
    using kept_run_t = typename kept_run_<Out>::type;

    // The state of a loop of cuts (design note 8): the count of its units, as
    // grains of one unit, the run of each cut output and each window, and the
    // body.  It lives in the frame of run_cuts_, which waits until each span
    // ended.  Each member writes only the parts of the units of the spans that
    // it took, as in the state of a grain loop, so the state states
    // shareable{} too.
    template <class Body, class Outs, class Ins>
    struct cut_span_loop_;
    template <class Body, class... Outs, class... Ins>
    struct[[= ::foundation::transfer::shareable{}]]
        cut_span_loop_<Body, ::foundation::core::Record<Outs...>, ::foundation::core::Record<Ins...>> {
        using body_type = Body;

        std::size_t grains = 0;
        ::foundation::core::Record<kept_run_t<Outs>...> outs{};
        ::foundation::core::Record<Ins...> ins{};
        Body const* body = nullptr;
    };

    // Refuses waiting ranges when the types show more of them than grains
    // (states_fewer_grains_).  The assertion stands in a function of its own, so a
    // refused loop gives no second error.
    template <typename Parts, typename... Outs>
    static void check_stated_counts_() noexcept {
        static_assert(!detail::states_fewer_grains_<Parts, Outs...>,
                      "a loop of ranges: waiting_parts states more ranges than the slots or a cut output hold grains.  "
                      "A body that waits for a sibling would wait for a range that does not exist.  State at most one "
                      "range for each grain");
    }

    // The error of a loop of ranges with fewer grains than its waiting ranges, whose
    // body can wait for a range that does not exist (design note 4).  A loop of no
    // grain runs no body, so it gives no error.
    template <typename Parts>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
    check_range_count_(Parts const& parts, std::size_t grains) noexcept {
        if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
            if (grains != 0 && grains < parts.ranges().raw()) [[unlikely]] {
                return ::foundation::core::err(::foundation::core::GrainError::FewerGrainsThanRanges);
            }
        } else {
            static_cast<void>(parts);
            static_cast<void>(grains);
        }
        return ::foundation::core::Unit{};
    }

    // Refuses the elements of a grain loop that two ranges could share (design
    // note 7).
    template <typename T, typename... Outs>
    static void check_grain_elements_() noexcept {
        using ::foundation::transfer::Property;
        static_assert(::foundation::transfer::holds(^^T, Property::Share) && detail::holds_its_objects_(^^T)
                          && detail::is_shard_element_(^^T)
                          && (detail::is_shard_element_(^^typename Outs::element_type) && ...)
                          && (detail::holds_its_objects_(^^typename Outs::element_type) && ...),
                      "for_each_grain_range: each range reads the run while a second range writes its slots and its "
                      "outputs.  The element of the run is not Shareable, an element of the slots or of a cut output "
                      "is not SendableBeside, or an element names an object past its own bytes, so two ranges could "
                      "write one object, or the compare of the bytes could miss one.  Give the loop runs of values "
                      "that own their parts");
        static_assert(
            detail::refuse_borrow_element_(^^T, "for_each_grain_range")
            && (detail::refuse_borrow_element_(^^typename Outs::element_type, "for_each_grain_range") && ...));
    }

    // Refuses a body of a grain loop that the policy of the loop refuses, with
    // the message of the verdict.  The ranges write their slots or outputs.
    template <::foundation::closure::SiblingWaits Waits, typename Body>
    static void check_grain_body_() noexcept {
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_closure(^^Body, grain_loop_body_policy<Waits>, "for_each_grain_range");
        static_assert(verdict.is_admitted(), verdict);
    }

    // The check of a grain loop on the calling thread, before a range starts
    // (design note 7).  The run holds the units of the plan, else
    // RunCountMismatch.  The slots hold one slot for each grain, and each cut
    // output holds the units of the plan, else OutputCountMismatch.  The
    // output of a scan is the run, or it shares no element of the run, else
    // PartialOverlap.  Complexity: O(1) for each output.
    template <::foundation::core::GrainInputs Inputs, std::size_t Grain, class T, class Slots, class... Outs,
              std::size_t... Os>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
    check_grain_call_(::foundation::core::GrainPlan<Grain> plan, ::foundation::core::View<T const> run,
                      Slots const& slots, ::foundation::core::Record<Outs...> const& outs,
                      std::index_sequence<Os...> /*outputs*/) noexcept {
        namespace core = ::foundation::core;
        std::size_t const units = plan.units().raw();
        if (run.size() != units) return core::err(core::GrainError::RunCountMismatch);
        if (slots.size() != plan.grain_count()) return core::err(core::GrainError::OutputCountMismatch);
        if (((outs.at(core::index<Os>()).size() != units) || ...)) {
            return core::err(core::GrainError::OutputCountMismatch);
        }
        if constexpr (Inputs == core::GrainInputs::RunAndCarries) {
            if (core::detail::is_partial_overlap_(
                    first_of_(core::detail::BaseLayerRead{}, run),
                    first_of_(core::detail::BaseLayerRead{}, outs.at(core::index<0>()).view()), units)) {
                return core::err(core::GrainError::PartialOverlap);
            }
        }
        return core::Unit{};
    }

    [[noreturn]] CRUCIBLE_COLD static void refuse_shared_run_() noexcept {
        ::foundation::core::fatal("for_each_grain_range: the run shares a byte with an output that the ranges write");
    }

    // Ends the process when the run shares a byte with an output that the
    // ranges write beside the range: the slots and each cut output of a Run
    // plan.  The one cut output of a RunAndCarries plan takes the overlap test
    // of the check of the call, and its slots are read.  A ViewMut is the one
    // writer of its run, so the slots and the cut outputs share no byte by
    // their types, and a View proves nothing.  Each route to such a share is a
    // deliberate cut, such as a ViewMut of slots cut from the run of the
    // input, so the door gives no error value (design note 7).  Complexity:
    // O(1) for each output.
    template <::foundation::core::GrainInputs Inputs, class T, class Slots, class... Outs, std::size_t... Os>
    static void check_run_apart_(::foundation::core::View<T const> run, Slots const& slots,
                                 ::foundation::core::Record<Outs...> const& outs,
                                 std::index_sequence<Os...> /*outputs*/) noexcept {
        namespace core = ::foundation::core;
        if constexpr (Inputs == core::GrainInputs::Run) {
            bool const is_shared = core::shares_bytes(run, core::View<T const>{slots.view()})
                                || (core::shares_bytes(run, outs.at(core::index<Os>()).view()) || ...);
            if (is_shared) [[unlikely]] {
                refuse_shared_run_();
            }
        } else {
            static_cast<void>(run);
            static_cast<void>(slots);
            static_cast<void>(outs);
        }
    }

    // The run of a cut output, which the output gives up, so the state of the
    // loop is its one holder (design note 8).  Complexity: O(1).
    template <class Out>
    [[nodiscard]] static kept_run_t<Out> take_kept_run_(Out&& whole) noexcept {
        namespace core = ::foundation::core;
        if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^core::ViewMut>) {
            return core::View<typename Out::element_type>{core::detail::take_run_(whole)};
        } else if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^core::StridedViewMut>) {
            return core::detail::take_view_for_frame_(core::ParallelForFrameKeyDoor::key_(), static_cast<Out&&>(whole));
        } else {
            return core::detail::take_segments_for_frame_(core::ParallelForFrameKeyDoor::key_(),
                                                          static_cast<Out&&>(whole));
        }
    }

    // The part of the units [first, end) of a cut output whose run the state of
    // the loop keeps: the elements of a ViewMut, the positions of axis 0 of a
    // StridedViewMut, or the segments of checked segments, each with the brand
    // of the output, through the key of the frame.  The words of the ranges
    // give each unit to one span, so no two spans share an element.
    // Complexity: O(rank).
    template <class Out>
    [[nodiscard]] static cut_part_t<Out> kept_part_(kept_run_t<Out> const& run, std::size_t first,
                                                    std::size_t end) noexcept {
        namespace core = ::foundation::core;
        core::detail::FrameKey const key = core::ParallelForFrameKeyDoor::key_();
        if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^core::ViewMut>) {
            return cut_part_t<Out>{key, span_window_(run, first, end)};
        } else if constexpr (::foundation::reflect::IsInstanceOf<Out, ^^core::StridedViewMut>) {
            return core::detail::frame_part_mut_<typename Out::brand_type>(key, run, core::index<0>(), first, end);
        } else {
            return core::detail::frame_segments_part_<typename Out::brand_type>(key, run, first, end);
        }
    }

    // Refuses the elements of a cut output that two ranges could share
    // (design note 8).  windows() admits only inputs whose elements two ranges
    // can read.
    template <typename... Outs, typename... Ins>
    static void check_cut_elements_(Cuts<Outs...> const& /*outputs*/, Windows<Ins...> const& /*inputs*/) noexcept {
        static_assert((detail::is_shard_element_(^^typename Outs::element_type) && ...)
                          && (detail::holds_its_objects_(^^typename Outs::element_type) && ...),
                      "for_each_cut: each range reads its windows while a second range writes its outputs.  An "
                      "element of a cut output is not SendableBeside, or it names an object past its own bytes, so "
                      "two ranges could write one object, or the compare of the bytes could miss one.  Give the loop "
                      "outputs of values that own their parts");
        static_assert((detail::refuse_borrow_element_(^^typename Outs::element_type, "for_each_cut") && ...));
    }

    // Refuses a body of a loop of cuts that the policy of the loop refuses,
    // with the message of the verdict.  The ranges write their outputs.
    template <::foundation::closure::SiblingWaits Waits, typename Body>
    static void check_cut_body_() noexcept {
        constexpr ::foundation::closure::ClosureVerdict verdict =
            ::foundation::closure::check_closure(^^Body, cut_loop_body_policy<Waits>, "for_each_cut");
        static_assert(verdict.is_admitted(), verdict);
    }

    // True when a window shares a byte with a cut output of the loop and is
    // not in place (design note 8).  Complexity: O(rank) for each output.
    template <class In, class... Outs, std::size_t... Os>
    [[nodiscard]] static bool meets_outputs_([[maybe_unused]] In const& window,
                                             [[maybe_unused]] ::foundation::core::Record<Outs...> const& outs,
                                             std::index_sequence<Os...> /*outputs*/) noexcept {
        return (detail::meets_cut_output_(window, outs.at(::foundation::core::index<Os>())) || ...);
    }

    // True when a cut output reads a run that shares a byte with a run that a
    // cut output of the loop writes (design note 8).  Complexity: O(1) for
    // each output.
    template <class Reader, class... Outs, std::size_t... Os>
    [[nodiscard]] static bool reads_outputs_([[maybe_unused]] Reader const& reader,
                                             [[maybe_unused]] ::foundation::core::Record<Outs...> const& outs,
                                             std::index_sequence<Os...> /*outputs*/) noexcept {
        return (detail::reads_written_(reader, outs.at(::foundation::core::index<Os>())) || ...);
    }

    // The check of a loop of cuts on the calling thread, before a range
    // starts (design note 8).  Each cut output holds the units of the plan,
    // else OutputCountMismatch.  Each window holds the units of the plan on
    // axis 0, else RunCountMismatch.  Each window shares no byte with a cut
    // output, or it is the output in place, and each run that a cut output
    // reads shares no byte with a written run, else PartialOverlap.
    // Complexity: O(rank) for each output and each pair of a window and an
    // output.
    template <class... Outs, class... Ins, std::size_t... Os, std::size_t... Ws>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
    check_cut_call_(::foundation::core::GrainPlan<1> plan,
                    [[maybe_unused]] ::foundation::core::Record<Outs...> const& outs,
                    [[maybe_unused]] ::foundation::core::Record<Ins...> const& ins,
                    [[maybe_unused]] std::index_sequence<Os...> outputs,
                    std::index_sequence<Ws...> /*windows*/) noexcept {
        namespace core = ::foundation::core;
        std::size_t const units = plan.units().raw();
        if (((detail::units_of_cut_(outs.at(core::index<Os>())) != units) || ...)) {
            return core::err(core::GrainError::OutputCountMismatch);
        }
        if (((ins.at(core::index<Ws>()).size(core::index<0>()) != units) || ...)) {
            return core::err(core::GrainError::RunCountMismatch);
        }
        if ((meets_outputs_(ins.at(core::index<Ws>()), outs, outputs) || ...)
            || (reads_outputs_(outs.at(core::index<Os>()), outs, outputs) || ...)) {
            return core::err(core::GrainError::PartialOverlap);
        }
        return core::Unit{};
    }

    // The elements [first, end) of a run of a loop, which the span of a member
    // holds.  The spans of a loop lie in its runs, so the window holds.
    // Complexity: O(1).
    template <class U>
    [[nodiscard]] static ::foundation::core::View<U> span_window_(::foundation::core::View<U> run, std::size_t first,
                                                                  std::size_t end) noexcept {
        return run.window(first, end - first).expect("a span of a loop lies in its run");
    }

    // The span of the grains [first, end) of a grain loop (design note 7): a
    // copy of the body gets the range of the grains, which holds the part of
    // the slots or of the one cut output of a scan that it writes, and the
    // part of each cut output of a Run plan.  The runner lends each part as a
    // ViewMut with the brand of its output, through the key of its frame: the
    // words of the ranges give each grain to one span, so no two spans share
    // an element.  A span of no grain gets no call.  Complexity: O(1), and the
    // cost of body.
    template <::foundation::core::GrainInputs Inputs, std::size_t Grain, class T, class SlotBrand, class Body,
              class... Outs, std::size_t... Os>
    static void run_grain_span_(span_loop_<Inputs, Grain, T, SlotBrand, Body, Outs...> const& loop, std::size_t first,
                                std::size_t end, std::index_sequence<Os...> /*outputs*/) noexcept {
        namespace core = ::foundation::core;
        if (first == end) return;
        core::detail::FrameKey const key = core::ParallelForFrameKeyDoor::key_();
        std::size_t const unit_first = first * Grain;
        std::size_t const unit_end = core::min(end * Grain, loop.units);
        core::View<T> const slots = span_window_(loop.slots, first, end);
        std::remove_const_t<Body> body = *loop.body;
        if constexpr (Inputs == core::GrainInputs::Run) {
            static_cast<void>(::foundation::linear::call_lent(
                body,
                core::GrainRangeKeyDoor::make_run_range_<Grain>(loop.run, core::GrainId{first},
                                                                core::ViewMut<T, SlotBrand>{key, slots}),
                cut_part_t<Outs>{key, span_window_(loop.outs.at(core::index<Os>()), unit_first, unit_end)}...));
        } else {
            static_cast<void>(::foundation::linear::call_lent(
                body,
                core::GrainRangeKeyDoor::make_scan_range_<Grain>(
                    loop.run, core::GrainId{first}, core::side_as<core::side::Carries>(core::View<T const>{slots}),
                    cut_part_t<Outs>{key, span_window_(loop.outs.at(core::index<0>()), unit_first, unit_end)}...)));
        }
    }

    // The span of the grains [first, end) of a grain loop of any outputs.
    template <::foundation::core::GrainInputs Inputs, std::size_t Grain, class T, class SlotBrand, class Body,
              class... Outs>
    static void run_span_(span_loop_<Inputs, Grain, T, SlotBrand, Body, Outs...> const& loop, std::size_t first,
                          std::size_t end) noexcept {
        run_grain_span_(loop, first, end, std::index_sequence_for<Outs...>{});
    }

    // Runs on the thread of one waiting part of a grain loop: the part runs
    // the grains of its own range as one span (design note 7).
    template <class Loop>
    static void run_waiting_range_(worker_frame_<Loop> const& frame) noexcept {
        Loop const& loop = *frame.loop;
        run_span_(loop, ::foundation::core::shard_start(loop.grains, frame.threads, frame.worker),
                  ::foundation::core::shard_start(loop.grains, frame.threads, frame.worker + 1));
    }

    // Runs the spans of a grain loop as one call of the shape on the host of the
    // parts (design note 7): the caller is a worker of the host, and each member
    // of the call runs the spans that it takes.  The run returns only after each
    // span ended, so the state of the loop outlives each span.
    template <typename Ctx, typename Parts, typename Loop>
    static void run_spans_on_host_(Ctx const& ctx, Parts const& parts, Loop const& loop,
                                   ::fixy::concurrent::CallShape shape) noexcept {
        using Worker = typename Parts::Worker;
        bool const has_run = parts.run(ctx, [&loop, shape](Worker& caller) noexcept {
            ::fixy::concurrent::TaskScope scope{};
            auto const each = [&loop](Worker& /*worker*/, ::fixy::concurrent::GrainSpan span) noexcept {
                run_span_(loop, span.first().raw(), span.end().raw());
            };
            return caller
                .for_each_span(scope, ::foundation::core::GrainPlan<1>{::foundation::core::ElementCount{loop.grains}},
                               shape, each)
                .is_ok();
        });
        CRUCIBLE_FATAL_INVARIANT(has_run);
    }

    // The span of the units [first, end) of a loop of cuts (design note 8): a
    // copy of the body gets the part of the span of each cut output and of
    // each window, on axis 0.  A span of no unit gets no call.  Complexity:
    // O(rank) for each output and each window, and the cost of body.
    template <class Body, class... Outs, class... Ins, std::size_t... Os, std::size_t... Ws>
    static void run_cut_span_(
        cut_span_loop_<Body, ::foundation::core::Record<Outs...>, ::foundation::core::Record<Ins...>> const& loop,
        std::size_t first, std::size_t end, std::index_sequence<Os...> /*outputs*/,
        std::index_sequence<Ws...> /*windows*/) noexcept {
        namespace core = ::foundation::core;
        if (first == end) return;
        Body body = *loop.body;
        static_cast<void>(::foundation::linear::call_lent(
            body, kept_part_<Outs>(loop.outs.at(core::index<Os>()), first, end)...,
            core::detail::strided_part_(loop.ins.at(core::index<Ws>()), core::index<0>(), first, end)...));
    }

    // The span of the units [first, end) of a loop of cuts of any outputs and
    // windows.
    template <class Body, class... Outs, class... Ins>
    static void
    run_span_(cut_span_loop_<Body, ::foundation::core::Record<Outs...>, ::foundation::core::Record<Ins...>> const& loop,
              std::size_t first, std::size_t end) noexcept {
        run_cut_span_(loop, first, end, std::index_sequence_for<Outs...>{}, std::index_sequence_for<Ins...>{});
    }

    // The run of each cut output of a grain loop, which the runner keeps in
    // the state of the loop: the outputs move in, and only the spans write
    // them.
    template <class... Outs, std::size_t... Os>
    [[nodiscard]] static ::foundation::core::Record<::foundation::core::View<typename Outs::element_type>...>
    take_output_runs_([[maybe_unused]] ::foundation::core::Record<Outs...>& outs,
                      std::index_sequence<Os...> /*outputs*/) noexcept {
        return ::foundation::core::Record<::foundation::core::View<typename Outs::element_type>...>{
            ::foundation::core::View<typename Outs::element_type>{
                ::foundation::core::detail::take_run_(outs.at(::foundation::core::index<Os>()))}...};
    }

    // The body of for_each_grain_range (design note 7).  The check of the call
    // comes first, and an error writes nothing.  Then the runner takes the run
    // of the slots and of each cut output into the state of the loop, and the
    // parts and the budget give the count of the ranges.  One range runs on
    // the calling thread as one span.  Waiting parts run each range on a
    // thread of its own.  Independent parts run one call of the ranges on the
    // host, whose members take spans of whole grains.
    template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
              typename SlotBrand, std::size_t SlotExtent, typename... Outs, typename Body>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
    run_grains_(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                ::foundation::core::GrainPlan<Grain> plan, ::foundation::core::View<T const> run,
                ::foundation::core::ViewMut<T, SlotBrand, SlotExtent>&& slots, Cuts<Outs...>&& outputs,
                Body& body) noexcept {
        check_stated_counts_<Parts, ::foundation::core::ViewMut<T, SlotBrand, SlotExtent>>();
        check_grain_elements_<T, Outs...>();
        constexpr ::foundation::closure::SiblingWaits waits =
            loop_waits<Parts::coupling, T, typename Outs::element_type...>;
        check_grain_body_<waits, Body>();
        // Each grain writes its slot, which is a T too.
        check_written_elements_<LoopDoor::GrainRange, waits, Body, T, typename Outs::element_type...>();
        check_read_elements_<LoopDoor::GrainRange, waits, Body,
                             ::foundation::reflect::Pack<T, typename Outs::element_type...>, T>();
        std::size_t const grains = plan.grain_count();
        auto checked = check_grain_call_<Inputs>(plan, run, slots, outputs.outs_, std::index_sequence_for<Outs...>{});
        if (checked.is_ok()) checked = check_range_count_(parts, grains);
        if (checked.is_err()) [[unlikely]] {
            return checked;
        }
        check_run_apart_<Inputs>(run, slots, outputs.outs_, std::index_sequence_for<Outs...>{});
        using Loop = span_loop_<Inputs, Grain, T, SlotBrand, Body const, Outs...>;
        Loop const loop{
            .run = run,
            .grains = grains,
            .units = plan.units().raw(),
            .slots = ::foundation::core::View<T>{::foundation::core::detail::take_run_(slots)},
            .outs = take_output_runs_(outputs.outs_, std::index_sequence_for<Outs...>{}),
            .body = &body,
        };
        ::fixy::concurrent::CallShape const shape = shape_loop_of(parts, budget, grains);
        if (grains == 0 || shape.most_ranges.raw() <= 1) {
            run_span_(loop, 0, grains);
        } else if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
            run_workers_<::fixy::concurrent::parallelism_rule_detail::kMaxFactor, &run_waiting_range_<Loop>>(
                ctx, loop, shape.most_ranges.raw(), thread_options_for(parts.options(), budget))
                .expect("for_each_grain_range: no thread of the ranges started.  The ranges wait on each other, so "
                        "they cannot run one after another on the calling thread");
        } else {
            run_spans_on_host_(ctx, parts, loop, shape);
        }
        return ::foundation::core::Unit{};
    }

    // The run of each cut output of a loop of cuts, which the runner keeps in
    // the state of the loop.
    template <class... Outs, std::size_t... Os>
    [[nodiscard]] static ::foundation::core::Record<kept_run_t<Outs>...>
    take_kept_runs_([[maybe_unused]] ::foundation::core::Record<Outs...>& outs,
                    std::index_sequence<Os...> /*outputs*/) noexcept {
        return ::foundation::core::Record<kept_run_t<Outs>...>{
            take_kept_run_<Outs>(std::move(outs.at(::foundation::core::index<Os>())))...};
    }

    // The body of for_each_cut (design note 8).  The check of the call comes
    // first, and an error writes nothing.  Then the runner takes the run of
    // each cut output and keeps each window in the state of the loop, and the
    // ranges run as in a grain loop of units of one grain each.
    template <typename Ctx, typename Parts, typename... Outs, typename... Ins, typename Body>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
    run_cuts_(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget, ::foundation::core::GrainPlan<1> plan,
              Cuts<Outs...>&& outputs, Windows<Ins...> const& inputs, Body& body) noexcept {
        check_stated_counts_<Parts, Outs...>();
        check_cut_elements_(outputs, inputs);
        constexpr ::foundation::closure::SiblingWaits waits =
            loop_waits<Parts::coupling, typename Outs::element_type..., typename Ins::element_type...>;
        check_cut_body_<waits, Body>();
        (check_lent_element_<LoopDoor::Cut, waits, Body, detail::cut_elements_lent_to_<Outs>,
                             typename Outs::element_type>(),
         ...);
        // A CheckedSegments writes elements of the type that it reads.
        check_reader_<LoopDoor::Cut, waits, Body, ::foundation::closure::LentTo::EachBody, Body,
                      typename Outs::element_type...>();
        (check_reader_<LoopDoor::Cut, waits, Body, detail::cut_elements_lent_to_<Outs>, typename Outs::element_type,
                       typename Outs::element_type...>(),
         ...);
        check_read_elements_<LoopDoor::Cut, waits, Body, ::foundation::reflect::Pack<typename Outs::element_type...>,
                             typename Ins::element_type...>();
        std::size_t const units = plan.units().raw();
        auto checked = check_cut_call_(plan, outputs.outs_, inputs.ins_, std::index_sequence_for<Outs...>{},
                                       std::index_sequence_for<Ins...>{});
        if (checked.is_ok()) checked = check_range_count_(parts, units);
        if (checked.is_err()) [[unlikely]] {
            return checked;
        }
        using Loop = cut_span_loop_<Body, ::foundation::core::Record<Outs...>, ::foundation::core::Record<Ins...>>;
        Loop const loop{
            .grains = units,
            .outs = take_kept_runs_(outputs.outs_, std::index_sequence_for<Outs...>{}),
            .ins = inputs.ins_,
            .body = &body,
        };
        ::fixy::concurrent::CallShape const shape = shape_loop_of(parts, budget, units);
        if (units == 0 || shape.most_ranges.raw() <= 1) {
            run_span_(loop, 0, units);
        } else if constexpr (Parts::coupling == BodyCoupling::WaitOnEachOther) {
            run_workers_<::fixy::concurrent::parallelism_rule_detail::kMaxFactor, &run_waiting_range_<Loop>>(
                ctx, loop, shape.most_ranges.raw(), thread_options_for(parts.options(), budget))
                .expect("for_each_cut: no thread of the ranges started.  The ranges wait on each other, so they "
                        "cannot run one after another on the calling thread");
        } else {
            run_spans_on_host_(ctx, parts, loop, shape);
        }
        return ::foundation::core::Unit{};
    }
};

// The call returns once every shard has run its body, and the region it
// hands back is recombined from the shards.  The parts state whether a shard
// can wait on another shard, and they give the workers: the host of
// independent parts, or one thread for each waiting part.  The budget states
// the bytes the bodies touch together, and choose_parallel_for_threads gives
// the count of the workers, per design note 4.  inputs are the runs that the
// bodies read, as reads() gives them, and a body that reads no other run
// takes reads() with no argument (design note 6).  A lambda with a large object by
// value states each parameter as auto or auto const& (the copy of the body at
// mint_parallel_for_n).
template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs,
          typename Body>
    requires CtxFitsParallelFor<N, Ctx, Parts, T, Whole, Brand, Body, Inputs...>
[[nodiscard]] ::fixy::OwnedRegion<T, Whole, Brand>
mint_parallel_for(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                  ::fixy::OwnedRegion<T, Whole, Brand>&& region, Reads<Inputs...> inputs, Body body) noexcept {
    // The constraint on the declaration reads the context.  The runner reads
    // it too, and asks for the background effect again before it starts a
    // thread of a waiting part.
    return ParallelForRunner::run_<N>(ctx, parts, budget, std::move(region), inputs, body);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// overload tests no call, as the twin of call_lent does: ParallelForCall
// refuses a linear body.  The twins of the other loops below do the same.
template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs,
          typename Body>
    requires ::foundation::core::LinearBody<Body>
void mint_parallel_for(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                       ::fixy::OwnedRegion<T, Whole, Brand>&& region, Reads<Inputs...> inputs,
                       Body body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that holds no linear value and does not copy, such as one that owns a
// HeapArray by value.  A loop calls copies of its body, so such a body binds to a
// deleted twin of the loop, and the refusal gives its reason.  The twins of the
// other loops below do the same.
template <class Body>
concept UncopiedBody = ::foundation::linear::HoldsNoLinearValue<Body> && (!std::is_copy_constructible_v<Body>);

#define CRUCIBLE_UNCOPIED_BODY_REFUSAL                                                                               \
    "the loop calls copies of its body, so the body must copy.  A capture of it does not copy, such as a HeapArray " \
    "or a Box by value.  Give a run to the loop in reads() or in windows(), or capture a value that copies"

template <std::size_t N, typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs,
          typename Body>
    requires(N > 1) && UncopiedBody<Body>
void mint_parallel_for(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                       ::fixy::OwnedRegion<T, Whole, Brand>&& region, Reads<Inputs...> inputs,
                       Body body) = delete(CRUCIBLE_UNCOPIED_BODY_REFUSAL);

// The loop over a region cut into a count of shards at run time: shard s
// holds the elements [shard_start(n, shards, s), shard_start(n, shards,
// s + 1)), and its body gets the run of the shard and its ShardSpot, beside
// the run of each input of reads().  The parts and the budget give the count
// of the ranges of the shards, as for for_each_grain_range (design note 7):
// waiting parts run each range on a thread of its own, and independent parts
// run one call of the ranges on the host, with the caller as a member, whose
// members take spans of whole shards.  The call returns the region whole once
// each shard has run its body.  mint_parallel_for keeps a count of shards in
// its type for a small fixed count, such as the two sides of a protocol.
//
// Copy of the body, also in mint_parallel_for
//   The shards of one member share one copy of a lambda whose copy is a copy of its
//   bytes, and whose call writes none of them.  Each shard calls a copy of its own of
//   each other body, such as a mutable lambda or an object of a named class.  So such
//   a body pays for a large object that it holds by value one time for each shard.
//   Write each parameter of the lambda as auto, auto const& or auto&&, and at most
//   eight of them.  A lambda with a parameter of a stated type, such as
//   View<float const> const&, with a constraint, such as std::integral auto, or with a
//   pack, such as auto const&..., also pays for a copy for each shard: no question
//   tells that its call writes no capture.  Give a large run to the door in reads(),
//   which lends each body a View of it.
//
// Complexity: O(shards) on the members, one copy of the body for each member or for
// each shard, and the cost of each body.
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs, typename Body,
          ::foundation::brand::IsBrand SplitName>
    requires CtxFitsParallelForN<Ctx, Parts, T, Whole, Brand, Body, Inputs...>
[[nodiscard]] ::foundation::core::scope_result_t<SplitName, ::fixy::OwnedRegion<T, Whole, Brand>>
mint_parallel_for_n(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                    ::fixy::OwnedRegion<T, Whole, Brand>&& region, ShardCount shards, Reads<Inputs...> inputs,
                    Body body) noexcept {
    ::foundation::linear::lend_kept(body);
    return ParallelForRunner::run_n_<SplitName>(ctx, parts, budget, std::move(region), shards, inputs, body);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs, typename Body>
    requires ::foundation::core::LinearBody<Body>
void mint_parallel_for_n(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                         ::fixy::OwnedRegion<T, Whole, Brand>&& region, ShardCount shards, Reads<Inputs...> inputs,
                         Body body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename... Inputs, typename Body>
    requires UncopiedBody<Body>
void mint_parallel_for_n(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                         ::fixy::OwnedRegion<T, Whole, Brand>&& region, ShardCount shards, Reads<Inputs...> inputs,
                         Body body) = delete(CRUCIBLE_UNCOPIED_BODY_REFUSAL);

// The loop over the grains of a plan (design note 7).  The call checks the
// run, the slots and each cut output one time, on the calling thread, and
// gives a GrainError with no write.  Then the parts and the budget give the
// count W of the ranges: range r holds the grains [shard_start(grains, W, r),
// shard_start(grains, W, r + 1)), and the members of the loop take spans of
// whole grains from the ranges.  The body of a span gets the GrainRange of
// its grains.  A Run plan writes one slot for each grain, and the body also
// gets the part of each cut output.  A RunAndCarries plan reads the slots as
// the carries of the grains and writes its one cut output.  The call returns
// once each span has run its body.  Complexity: O(W) on the calling thread,
// and the cost of each body.
template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
          typename SlotBrand, std::size_t SlotExtent, typename... Outs, typename Body>
    requires CtxFitsGrainLoop<Inputs, Grain, Ctx, Parts, T, SlotBrand, Body, Outs...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError> for_each_grain_range(
    Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget, ::foundation::core::GrainPlan<Grain> plan,
    std::type_identity_t<::foundation::core::View<T const>> run,
    ::foundation::core::ViewMut<T, SlotBrand, SlotExtent> slots, Cuts<Outs...> outputs, Body body) noexcept {
    ::foundation::linear::lend_kept(body);
    return ParallelForRunner::run_grains_<Inputs>(ctx, parts, budget, plan, run, std::move(slots), std::move(outputs),
                                                  body);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
          typename SlotBrand, std::size_t SlotExtent, typename... Outs, typename Body>
    requires ::foundation::core::LinearBody<Body>
void for_each_grain_range(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                          ::foundation::core::GrainPlan<Grain> plan,
                          std::type_identity_t<::foundation::core::View<T const>> run,
                          ::foundation::core::ViewMut<T, SlotBrand, SlotExtent> slots, Cuts<Outs...> outputs,
                          Body body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename Parts, typename T,
          typename SlotBrand, std::size_t SlotExtent, typename... Outs, typename Body>
    requires UncopiedBody<Body>
void for_each_grain_range(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                          ::foundation::core::GrainPlan<Grain> plan,
                          std::type_identity_t<::foundation::core::View<T const>> run,
                          ::foundation::core::ViewMut<T, SlotBrand, SlotExtent> slots, Cuts<Outs...> outputs,
                          Body body) = delete(CRUCIBLE_UNCOPIED_BODY_REFUSAL);

// waiting_parts() with no count binds to this overload, so the refusal gives its
// reason (design note 4).  The twin of for_each_cut below does the same.
#define CRUCIBLE_UNCOUNTED_RANGES_REFUSAL                                                                            \
    "waiting_parts() states no count of ranges, and a body that waits for a sibling counts on each of them.  State " \
    "the count with waiting_parts(ranges) or waiting_parts<Count>()"

template <::foundation::core::GrainInputs Inputs, std::size_t Grain, typename Ctx, typename T, typename SlotBrand,
          std::size_t SlotExtent, typename... Outs, typename Body>
void for_each_grain_range(Ctx const& ctx, WaitingParts parts, ::fixy::concurrent::WorkBudget budget,
                          ::foundation::core::GrainPlan<Grain> plan,
                          std::type_identity_t<::foundation::core::View<T const>> run,
                          ::foundation::core::ViewMut<T, SlotBrand, SlotExtent> slots, Cuts<Outs...> outputs,
                          Body body) = delete(CRUCIBLE_UNCOUNTED_RANGES_REFUSAL);

// The loop over the units of a plan (design note 8).  The call checks each cut
// output and each window one time, on the calling thread, and gives a
// GrainError with no write.  Then the parts and the budget give the count W
// of the ranges, as for for_each_grain_range: range r holds the units
// [shard_start(units, W, r), shard_start(units, W, r + 1)), and the members of
// the loop take spans of whole units from the ranges.  The body of a span gets
// the part of the span of each cut output, which it writes, and of each
// window, which it reads.  The call returns once each span has run its body.
// Complexity: O(W) on the calling thread, and the cost of each body.
template <typename Ctx, typename Parts, typename... Outs, typename... Ins, typename Body>
    requires CtxFitsCutLoop<Ctx, Parts, Body, cut_part_t<Outs>..., Ins const&...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::GrainError>
for_each_cut(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget, ::foundation::core::GrainPlan<1> plan,
             Cuts<Outs...> outputs, Windows<Ins...> inputs, Body body) noexcept {
    ::foundation::linear::lend_kept(body);
    return ParallelForRunner::run_cuts_(ctx, parts, budget, plan, std::move(outputs), inputs, body);
}

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
template <typename Ctx, typename Parts, typename... Outs, typename... Ins, typename Body>
    requires ::foundation::core::LinearBody<Body>
void for_each_cut(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                  ::foundation::core::GrainPlan<1> plan, Cuts<Outs...> outputs, Windows<Ins...> inputs,
                  Body body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

template <typename Ctx, typename Parts, typename... Outs, typename... Ins, typename Body>
    requires UncopiedBody<Body>
void for_each_cut(Ctx const& ctx, Parts parts, ::fixy::concurrent::WorkBudget budget,
                  ::foundation::core::GrainPlan<1> plan, Cuts<Outs...> outputs, Windows<Ins...> inputs,
                  Body body) = delete(CRUCIBLE_UNCOPIED_BODY_REFUSAL);

template <typename Ctx, typename... Outs, typename... Ins, typename Body>
void for_each_cut(Ctx const& ctx, WaitingParts parts, ::fixy::concurrent::WorkBudget budget,
                  ::foundation::core::GrainPlan<1> plan, Cuts<Outs...> outputs, Windows<Ins...> inputs,
                  Body body) = delete(CRUCIBLE_UNCOUNTED_RANGES_REFUSAL);

}  // namespace fixy::spawn
