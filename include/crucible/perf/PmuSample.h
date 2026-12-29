#pragma once

#include <crucible/perf/GlobalId.h>
#include <crucible/perf/LoadOptions.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Refined.h>
#include <fixy/os/OwnedMmap.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf {

namespace detail {
struct FacadeDoor;
}  // namespace detail

// These numeric values are wire protocol with the kernel-side BPF
// program and must not be renumbered.  Values 0 and 1 are reserved
// for cycles and L1D misses, which fire far too often to route
// through BPF, so this facade never emits them.  A reader that
// switches on the discriminator treats 0 and 1 as unknown rather
// than unreachable.
enum class PmuEventType : uint8_t {
    LlcMiss = 2,
    BranchMiss = 3,
    DtlbMiss = 4,
    // The two units of the instruction-based sampling (IBS) of AMD.  Only an AMD
    // processor with IBS has them, and a virtual machine has them only when its host
    // gives them to the guest.
    IbsOp = 5,
    IbsFetch = 6,
    MajorPageFault = 7,
    CpuMigration = 8,
    AlignmentFault = 9,
};

// What a load reached for one event type.  An event type that is not attached gives
// no sample, and that tells nothing about the program.
enum class EventReach : uint8_t {
    // The kernel refused the event or its program.
    refused = 0,
    // The host has no unit that counts the event.
    no_unit = 1,
    attached = 2,
};

struct EventAttach {
    // The error of the kernel, or zero for an attached event.  The default is the
    // error of a facade that holds no load.
    ::foundation::os::Errno error = ::foundation::os::Errno::ebadf;
    EventReach reach = EventReach::refused;
    ::fixy::FixedArray<uint8_t, 3> _pad{};
};

// ip is the user address of the event.  A CPU migration has none, because the
// scheduler moves the task, so its ip is zero.
//
// commit is the commit word of a slot, and it holds the ticket of the write
// (the ring ticket of fixy/os/OwnedMmap.h).  The other fields of a slot are
// a record only for a reader that asks for that ticket.
//
// The struct is 32 bytes, which divides the 64-byte cache line evenly, so
// no slot in the ring straddles two lines.
struct PmuSampleEvent {
    uint64_t ip = 0;
    GlobalThreadId tid{};
    uint8_t event_type = 0;
    ::fixy::FixedArray<uint8_t, 3> _pad;
    uint64_t ts_ns = 0;  // kernel monotonic clock
    uint64_t commit = 0;  // the ticket of the write
};

// write_idx counts each claim of a slot, and dropped counts the claims whose
// write dropped (the ring ticket of fixy/os/OwnedMmap.h).
struct PmuSampleHeader {
    uint64_t write_idx = 0;
    uint64_t dropped = 0;
    ::fixy::FixedArray<uint64_t, 6> _pad;
};

// This value mirrors the ring size the kernel-side program was built
// with.  Changing one side alone breaks the shared layout.
constexpr uint32_t PMU_SAMPLE_CAPACITY = 32768;
[[maybe_unused]] constexpr uint32_t PMU_SAMPLE_MASK = PMU_SAMPLE_CAPACITY - 1;

class PmuSample {
public:
    // One claim of a slot is one sample, so the write index is also the
    // sample count and no separate scalar accessor exists.
    struct Snapshot {
        uint64_t samples = 0;

        [[nodiscard]] Snapshot operator-(const Snapshot& older) const noexcept {
            return Snapshot{.samples = ::fixy::saturating_sub(samples, older.samples)};
        }
    };

    [[nodiscard]] Snapshot snapshot() const noexcept;

    // The kernel samples the task whose TID equals the process TGID,
    // so only the main thread of this process appears here.
    //
    // The kernel writes this memory while the reader walks it, so read
    // the record of a ticket through its commit word, with
    // read_ticket<&PmuSampleEvent::commit>.  A record that the ring wrote
    // over, that is not whole yet, or whose write dropped gives no value.
    [[nodiscard]] ::fixy::mmap::SharedView<const PmuSampleEvent> timeline_view(this PmuSample const& self
                                                                               CRUCIBLE_LIFETIMEBOUND) noexcept;
    void timeline_view(this PmuSample const&& self) =
        delete("the view borrows the ring of the facade, which a temporary facade ends");

    // Slot order, not ts_ns, is the order in which samples were
    // recorded.  Cores overflow in parallel, so two samples can carry
    // the same ts_ns while landing at different indices.  Walk a
    // window in index order and use ts_ns only as an absolute time.
    [[nodiscard]] uint64_t timeline_write_index() const noexcept;

    // The count of the claims whose write dropped.  A count that grows
    // with each lap of the ring shows a slot that a program never left.
    [[nodiscard]] uint64_t timeline_dropped() const noexcept;

    // What the load reached for type.  A reader that finds no sample of type asks
    // this first.  Complexity: linear in the event types.
    [[nodiscard]] EventAttach attach_of(PmuEventType type) const noexcept;

    // The count of the event types that attached.  attach_of tells which ones.
    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<8>, std::size_t> attached_programs() const noexcept;

    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<8>, std::size_t> attach_failures() const noexcept;

    PmuSample(const PmuSample&) = delete("PmuSample owns unique BPF object + perf_event FDs + mmap");
    PmuSample& operator=(const PmuSample&) = delete("PmuSample owns unique BPF object + perf_event FDs + mmap");
    PmuSample(PmuSample&&) noexcept;
    PmuSample& operator=(PmuSample&&) noexcept;
    ~PmuSample();

private:
    // The door builds the facade in each load.
    friend struct detail::FacadeDoor;
    // The key of the owner door of the Box of the state (borrow_owned of
    // foundation/core/Ref.h).
    using OwnerKey = ::foundation::core::box_owner_key<PmuSample>;
    struct State;
    explicit PmuSample(::fixy::Box<State> state) noexcept;

    // A moved-from facade holds no state.  Each constructor sets the member,
    // so it has no default initializer: one here would end a Box in each unit
    // that sees only the declaration of State.
    ::fixy::Option<::fixy::Box<State>> state_;
};

// An event type the machine does not support is skipped, so a partial
// attach still yields a usable facade, and attach_of tells each type.  The
// IBS events and the CPU migration count the kernel too (the space of an
// event of fixy/os/PerfEvent.h), so they need CAP_PERFMON where
// perf_event_paranoid is 2 or more.  Returns none only when
// perf_event_open refuses every event type, when CAP_PERFMON is missing on
// a host with perf_event_paranoid above 2, or when the verifier rejects
// the program.
//
// The PmuPeriods of the options can give the sample period of each class of
// event in place of its default (crucible/perf/LoadOptions.h):
//
//   hardware    cache, branch and TLB, default 10000
//   dynamic     the two AMD events, default 100000
//   software    the software events, default 1
//
// A smaller period samples more densely.  No floor is enforced, because a
// diagnostic run may legitimately want a very dense sample, but a hardware
// period below 1000 can drive a sustained NMI flood across every CPU on
// the machine.
//
// The load takes the startup load context.  Its row carries Block,
// because the load waits in the kernel while the verifier examines the
// program.  The options give the reports of the load and the periods.
[[nodiscard]] ::fixy::Option<PmuSample> load_pmu_sample(::fixy::InitLoadCtx const&,
                                                        LoadOptions const& options = LoadOptions{}) noexcept;

// The load opens per-CPU perf event descriptors, maps the sample ring,
// and calls bpf(BPF_PROG_LOAD).  That last call enters the kernel and
// waits while the verifier walks the program.  The wait is why the row
// carries Block.  IO covers the bpf, perf_event_open and mmap traffic.
// Alloc covers the state the load path takes from the heap.
//
// The startup load context and the background load context each claim
// Block on top of Alloc and IO, so each passes this gate.  The cold init
// context and the compile context stop at IO, and the gate refuses
// both.  The second argument is the startup load context that the load
// takes.

using pmu_sample_required_row =
    ::foundation::effects::Row<::foundation::effects::Effect::Alloc, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Block>;

template <class Ctx>
concept CtxFitsPmuSampleMint =
    ::foundation::effects::IsCtx<Ctx> && ::foundation::effects::Subrow<pmu_sample_required_row, typename Ctx::row_type>;

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsPmuSampleMint<Ctx>
[[nodiscard]] inline ::fixy::Option<PmuSample> mint_pmu_sample(Ctx const&, ::fixy::InitLoadCtx const& init,
                                                               LoadOptions const& options = LoadOptions{}) noexcept {
    return load_pmu_sample(init, options);
}

}  // namespace crucible::perf
