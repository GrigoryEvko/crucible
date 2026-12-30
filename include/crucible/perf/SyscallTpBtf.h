#pragma once

#include <crucible/perf/CountRange.h>
#include <crucible/perf/CounterDelta.h>
#include <crucible/perf/SyscallLatency.h>  // for TimelineSyscallEvent, TimelineHeader, TIMELINE_CAPACITY

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Refined.h>
#include <fixy/os/OwnedMmap.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf {

class SyscallTpBtf {
public:
    // Both fields count upward forever, so an ordered post-minus-pre
    // subtraction never underflows.  The saturation of growth_between
    // guards against a caller that swapped the two snapshots.  A
    // timeline_index delta larger than the ring capacity means the
    // window overwrote its own oldest events.
    struct Snapshot {
        uint64_t total_syscalls = 0;
        uint64_t timeline_index = 0;

        [[nodiscard]] Snapshot operator-(const Snapshot& older) const noexcept { return growth_between(older, *this); }
    };

    [[nodiscard]] Snapshot snapshot() const noexcept;

    // The calls that ended since older, a snapshot of this facade, and that began after the
    // load.  The range starts at the ones that the programs counted.  It ends at these with
    // each call that a skipped run or a lost start can have hidden since the load
    // (crucible/perf/CountRange.h).  The read makes one bpf system call for each program, and
    // a moved-from facade gives ebadf.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxMayReadSkippedRuns<Ctx>
    [[nodiscard]] ::fixy::Result<CountRange, ::foundation::os::Errno>
    count_since(Ctx const& ctx, Snapshot const& older) const noexcept {
        return count_since_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx), older.total_syscalls);
    }

    // Reading the count is one load of the mapped counter.  It makes no
    // system call, so a read adds nothing to the count.
    [[nodiscard]] uint64_t total_syscalls() const noexcept;

    // The kernel writes this memory while the reader walks it, so read
    // the record of a ticket through its commit word, with
    // read_ticket<&TimelineSyscallEvent::commit>.  A record that the ring
    // wrote over, that is not whole yet, or whose write dropped gives no
    // value.
    [[nodiscard]] ::fixy::mmap::SharedView<const TimelineSyscallEvent> timeline_view(this SyscallTpBtf const& self
                                                                                     CRUCIBLE_LIFETIMEBOUND) noexcept;
    void timeline_view(this SyscallTpBtf const&& self) =
        delete("the view borrows the ring of the facade, which a temporary facade ends");

    // The index counts claims forever, so the newest ticket is
    // `write_idx - 1`, and its slot is that ticket masked to the capacity.
    [[nodiscard]] uint64_t timeline_write_index() const noexcept;

    // The count of the claims whose write dropped, and of the calls whose
    // start found no room.  A count that grows with each lap of the ring
    // shows a slot that a program never left.
    [[nodiscard]] uint64_t timeline_dropped() const noexcept;

    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<8>, std::size_t> attached_programs() const noexcept;

    // A non-zero count means this kernel carries no BTF type
    // information.  A load with the reports each_step of its
    // LoadOptions gives the detail.
    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<8>, std::size_t> attach_failures() const noexcept;

    SyscallTpBtf(const SyscallTpBtf&) =
        delete("SyscallTpBtf owns unique BPF object + mmap — copying would double-close");
    SyscallTpBtf&
    operator=(const SyscallTpBtf&) = delete("SyscallTpBtf owns unique BPF object + mmap — copying would double-close");
    SyscallTpBtf(SyscallTpBtf&&) noexcept;
    SyscallTpBtf& operator=(SyscallTpBtf&&) noexcept;
    ~SyscallTpBtf();

private:
    // The door builds the facade in each load.
    friend struct detail::FacadeDoor;
    // The key of the owner door of the Box of the state (borrow_owned of
    // foundation/core/Ref.h).
    using OwnerKey = ::foundation::core::box_owner_key<SyscallTpBtf>;
    struct State;
    explicit SyscallTpBtf(::fixy::Box<State> state) noexcept;

    [[nodiscard]] ::fixy::Result<CountRange, ::foundation::os::Errno> count_since_(SkippedRunsKey key,
                                                                                   uint64_t older) const noexcept;

    // A moved-from facade holds no state.  Each constructor sets the member,
    // so it has no default initializer: one here would end a Box in each unit
    // that sees only the declaration of State.
    ::fixy::Option<::fixy::Box<State>> state_;
};

// Both the syscall-enter and the syscall-exit program must attach.  A half
// attach records entry timestamps that no exit ever consumes, so the load
// fails instead.
//
// The BTF-typed raw tracepoints need a kernel built with
// CONFIG_DEBUG_INFO_BTF=y, which also puts the type information at
// /sys/kernel/btf/vmlinux.  Returns none on a kernel that carries no such
// type information, and when CAP_BPF or CAP_PERFMON is missing or the
// verifier rejects the program.
//
// The load takes the startup load context.  Its row carries Block,
// because the load waits in the kernel while the verifier examines the
// program.
[[nodiscard]] ::fixy::Option<SyscallTpBtf> load_syscall_tp_btf(::fixy::InitLoadCtx const&,
                                                               LoadOptions const& options = LoadOptions{}) noexcept;

// The load attaches to the raw syscall tracepoints, maps the timeline
// ring, and calls bpf(BPF_PROG_LOAD).  That last call enters the kernel
// and waits while the verifier walks the program.  The wait is why the
// row carries Block.  IO covers the bpf, perf_event_open and mmap
// traffic.  Alloc covers the state the load path takes from the heap.
//
// The startup load context and the background load context each claim
// Block on top of Alloc and IO, so each passes this gate.  The cold init
// context and the compile context stop at IO, and the gate refuses
// both.  The second argument is the startup load context that the load
// takes.

using syscall_tp_btf_required_row =
    ::foundation::effects::Row<::foundation::effects::Effect::Alloc, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Block>;

template <class Ctx>
concept CtxFitsSyscallTpBtfMint = ::foundation::effects::IsCtx<Ctx>
                               && ::foundation::effects::Subrow<syscall_tp_btf_required_row, typename Ctx::row_type>;

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsSyscallTpBtfMint<Ctx>
[[nodiscard]] inline ::fixy::Option<SyscallTpBtf>
mint_syscall_tp_btf(Ctx const&, ::fixy::InitLoadCtx const& init, LoadOptions const& options = LoadOptions{}) noexcept {
    return load_syscall_tp_btf(init, options);
}

}  // namespace crucible::perf
