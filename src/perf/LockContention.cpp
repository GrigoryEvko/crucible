#include <crucible/perf/LockContention.h>

#include <crucible/perf/detail/BpfHub.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf {

// The tag of the mapping of the facade.  The mapping takes the singleton
// root of the tag, so the tag has a stable identity and external linkage.
struct LockContentionRingTag {};

struct LockContention::State : detail::RingState<LockContentionRingTag, TimelineLockEvent> {};

LockContention::LockContention(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
LockContention::LockContention(LockContention&&) noexcept = default;
LockContention& LockContention::operator=(LockContention&&) noexcept = default;
LockContention::~LockContention() = default;

namespace {

[[nodiscard]] detail::RingSpec ring_spec(LoadReports reports) noexcept {
    // The attach is all-or-nothing.  With the enter tracepoint attached but
    // the exit one missing, wait-start entries fill the map to its capacity,
    // and contention data is lost silently past that point.
    return detail::RingSpec{
        .load = {.facade = "lock_contention",
                 .bytecode = detail::lock_contention_bpf_object(),
                 .min_attached = 2,
                 .attach_advice = "expected 2 tracepoint attachments (sys_enter_futex and sys_exit_futex), got "
                                  "fewer (kernel missing futex syscall tracepoints, or partial CAP_BPF rejection)",
                 .reports = reports},
        .timeline_map = "lock_timeline",
        .counter_map = "lock_wait_count",
    };
}

}  // namespace

::fixy::Option<LockContention> load_lock_contention(::fixy::InitLoadCtx const& ctx,
                                                    ::foundation::os::RootSetRef const& roots,
                                                    LoadOptions const& options) noexcept {
    return detail::load_ring<LockContention>(ctx, roots, ring_spec(options.reports));
}

::fixy::Option<LockContention> detail::load_lock_contention_against(::fixy::InitLoadCtx const& ctx,
                                                                    ::foundation::os::RootSetRef const& roots,
                                                                    LoadFacts const& facts,
                                                                    LoadOptions const& options) noexcept {
    return load_ring<LockContention>(ctx, roots, facts, ring_spec(options.reports));
}

uint64_t LockContention::wait_count() const noexcept { return detail::ring_count(state_); }

::fixy::mmap::SharedView<const TimelineLockEvent> LockContention::timeline_view(this LockContention const& self
                                                                                CRUCIBLE_LIFETIMEBOUND) noexcept {
    return detail::ring_events(OwnerKey{}, self.state_);
}

uint64_t LockContention::timeline_write_index() const noexcept { return detail::ring_write_index(state_); }

uint64_t LockContention::timeline_dropped() const noexcept { return detail::ring_dropped(state_); }

::fixy::Refined<::fixy::bounded_above<8>, std::size_t> LockContention::attached_programs() const noexcept {
    return detail::attached_programs(state_);
}

::fixy::Refined<::fixy::bounded_above<8>, std::size_t> LockContention::attach_failures() const noexcept {
    return detail::attach_failures(state_);
}

::fixy::Result<CountRange, ::foundation::os::Errno> LockContention::count_since_(SkippedRunsKey key,
                                                                                 uint64_t older) const noexcept {
    return detail::ring_count_since(state_, key, older);
}

LockContention::Snapshot LockContention::snapshot() const noexcept {
    return Snapshot{
        .wait_count = wait_count(),
        .timeline_index = timeline_write_index(),
    };
}

}  // namespace crucible::perf
