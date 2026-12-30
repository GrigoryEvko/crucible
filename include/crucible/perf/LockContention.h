#pragma once

#include <crucible/perf/CountRange.h>
#include <crucible/perf/CounterDelta.h>
#include <crucible/perf/GlobalId.h>
#include <crucible/perf/LoadOptions.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Refined.h>
#include <fixy/os/OwnedMmap.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf {

// The kernel-side program writes into the same byte offsets userspace
// reads.  commit is the commit word of a slot, and it holds the ticket of
// the write (the ring ticket of fixy/os/OwnedMmap.h).  The other fields of
// a slot are a record only for a reader that asks for that ticket.
//
// The struct fills one cache line of 64 bytes.
struct TimelineLockEvent {
    uint64_t futex_addr = 0;
    uint64_t wait_ns = 0;
    GlobalThreadId tid{};
    uint32_t _pad = 0;
    uint64_t ts_ns = 0;  // kernel monotonic clock
    uint64_t commit = 0;  // the ticket of the write
    ::fixy::FixedArray<uint64_t, 3> _pad8;
};

}  // namespace crucible::perf

#include <crucible/perf/SchedSwitch.h>  // for TimelineHeader, TIMELINE_CAPACITY

namespace crucible::perf {

class LockContention {
public:
    // Both fields count upward forever, so an ordered post-minus-pre
    // subtraction never underflows.  The saturation of growth_between
    // guards against a caller that swapped the two snapshots.  A
    // timeline_index delta larger than the ring capacity means the
    // window overwrote its own oldest events.
    struct Snapshot {
        uint64_t wait_count = 0;
        uint64_t timeline_index = 0;

        [[nodiscard]] Snapshot operator-(const Snapshot& older) const noexcept { return growth_between(older, *this); }
    };

    [[nodiscard]] Snapshot snapshot() const noexcept;

    // The waits that ended since older, a snapshot of this facade, and that began after the
    // load.  The range starts at the ones that the programs counted.  It ends at these with
    // each wait that a skipped run or a lost start can have hidden since the load
    // (crucible/perf/CountRange.h).  A skipped run of another futex call widens the range too.
    // The read makes one bpf system call for each program, and a moved-from facade gives ebadf.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxMayReadSkippedRuns<Ctx>
    [[nodiscard]] ::fixy::Result<CountRange, ::foundation::os::Errno>
    count_since(Ctx const& ctx, Snapshot const& older) const noexcept {
        return count_since_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx), older.wait_count);
    }

    // One count is one return from a blocking futex wait, so an
    // uncontended lock that never leaves userspace is invisible here.
    // Reading the count is one load of the mapped counter and no
    // system call.
    [[nodiscard]] uint64_t wait_count() const noexcept;

    // The kernel writes this memory while the reader walks it, so read
    // the record of a ticket through its commit word, with
    // read_ticket<&TimelineLockEvent::commit>.  A record that the ring
    // wrote over, that is not whole yet, or whose write dropped gives no
    // value.
    [[nodiscard]] ::fixy::mmap::SharedView<const TimelineLockEvent> timeline_view(this LockContention const& self
                                                                                  CRUCIBLE_LIFETIMEBOUND) noexcept;
    void timeline_view(this LockContention const&& self) =
        delete("the view borrows the ring of the facade, which a temporary facade ends");

    // The index counts claims forever, so the newest ticket is
    // `write_idx - 1`, and its slot is that ticket masked to the capacity.
    [[nodiscard]] uint64_t timeline_write_index() const noexcept;

    // The count of the claims whose write dropped, and of the waits whose
    // start found no room.  A count that grows with each lap of the ring
    // shows a slot that a program never left.
    [[nodiscard]] uint64_t timeline_dropped() const noexcept;

    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<8>, std::size_t> attached_programs() const noexcept;

    // A load with the reports each_step of its LoadOptions names the
    // tracepoint that was unavailable.
    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<8>, std::size_t> attach_failures() const noexcept;

    LockContention(const LockContention&) =
        delete("LockContention owns unique BPF object + mmap — copying would double-close");
    LockContention& operator=(const LockContention&) =
        delete("LockContention owns unique BPF object + mmap — copying would double-close");
    LockContention(LockContention&&) noexcept;
    LockContention& operator=(LockContention&&) noexcept;
    ~LockContention();

private:
    // The door builds the facade in each load.
    friend struct detail::FacadeDoor;
    // The key of the owner door of the Box of the state (borrow_owned of
    // foundation/core/Ref.h).
    using OwnerKey = ::foundation::core::box_owner_key<LockContention>;
    struct State;
    explicit LockContention(::fixy::Box<State> state) noexcept;

    [[nodiscard]] ::fixy::Result<CountRange, ::foundation::os::Errno> count_since_(SkippedRunsKey key,
                                                                                   uint64_t older) const noexcept;

    // A moved-from facade holds no state.  Each constructor sets the member,
    // so it has no default initializer: one here would end a Box in each unit
    // that sees only the declaration of State.
    ::fixy::Option<::fixy::Box<State>> state_;
};

// Both the futex-enter and the futex-exit tracepoint must attach.  A half
// attach records entry timestamps that no exit ever consumes, so the load
// fails instead.
//
// Returns none when the kernel refuses: no CAP_BPF or CAP_PERFMON, a
// kernel without the syscall tracepoints, or a verifier rejection.  The
// reports of the options choose the lines on stderr: failures writes lines
// for the refusal, each_step also writes the log of the verifier, and none
// writes no line.
//
// The load takes the startup load context.  Its row carries Block,
// because the load waits in the kernel while the verifier examines the
// program.  The probe of each tracepoint reads beneath the sys root of
// roots, so a set with no sys root loads no program.
[[nodiscard]] ::fixy::Option<LockContention> load_lock_contention(::fixy::InitLoadCtx const&,
                                                                  ::foundation::os::RootSetRef const& roots,
                                                                  LoadOptions const& options = LoadOptions{}) noexcept;

// The load attaches to the futex tracepoints, maps the timeline ring,
// and calls bpf(BPF_PROG_LOAD).  That last call enters the kernel and
// waits while the verifier walks the program.  The wait is why the row
// carries Block.  IO covers the bpf, perf_event_open and mmap traffic.
// Alloc covers the state the load path takes from the heap.
//
// The startup load context and the background load context each claim
// Block on top of Alloc and IO, so each passes this gate.  The cold init
// context and the compile context stop at IO, and the gate refuses
// both.  The second argument is the startup load context that the load
// takes, the third is the set of roots of its probe, and the fourth gives
// the options of the load.

using lock_contention_required_row =
    ::foundation::effects::Row<::foundation::effects::Effect::Alloc, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Block>;

template <class Ctx>
concept CtxFitsLockContentionMint = ::foundation::effects::IsCtx<Ctx>
                                 && ::foundation::effects::Subrow<lock_contention_required_row, typename Ctx::row_type>;

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsLockContentionMint<Ctx>
[[nodiscard]] inline ::fixy::Option<LockContention>
mint_lock_contention(Ctx const&, ::fixy::InitLoadCtx const& init, ::foundation::os::RootSetRef const& roots,
                     LoadOptions const& options = LoadOptions{}) noexcept {
    return load_lock_contention(init, roots, options);
}

}  // namespace crucible::perf
