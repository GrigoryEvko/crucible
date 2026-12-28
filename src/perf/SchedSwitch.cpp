#include <crucible/perf/SchedSwitch.h>

#include <crucible/perf/detail/BpfHub.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf {

// The tag of the mapping of the facade.  The mapping takes the singleton
// root of the tag, so the tag has a stable identity and external linkage.
struct SchedSwitchRingTag {};

struct SchedSwitch::State : detail::RingState<SchedSwitchRingTag, TimelineSchedEvent> {};

SchedSwitch::SchedSwitch(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
SchedSwitch::SchedSwitch(SchedSwitch&&) noexcept = default;
SchedSwitch& SchedSwitch::operator=(SchedSwitch&&) noexcept = default;
SchedSwitch::~SchedSwitch() = default;

namespace {

[[nodiscard]] detail::RingSpec ring_spec(LoadReports reports) noexcept {
    return detail::RingSpec{
        .load = {.facade = "sched_switch",
                 .bytecode = detail::sched_switch_bpf_object(),
                 .attach_advice = "no programs attached (apply CAP_BPF+CAP_PERFMON+CAP_DAC_READ_SEARCH; kernel "
                                  "missing sched_switch tracepoint)",
                 .reports = reports},
        .timeline_map = "sched_timeline",
        .counter_map = "cs_count",
    };
}

}  // namespace

::fixy::Option<SchedSwitch> load_sched_switch(::fixy::InitLoadCtx const& ctx, ::foundation::os::RootSetRef const& roots,
                                              LoadOptions const& options) noexcept {
    return detail::load_ring<SchedSwitch>(ctx, roots, ring_spec(options.reports));
}

::fixy::Option<SchedSwitch> detail::load_sched_switch_against(::fixy::InitLoadCtx const& ctx,
                                                              ::foundation::os::RootSetRef const& roots,
                                                              LoadFacts const& facts,
                                                              LoadOptions const& options) noexcept {
    return load_ring<SchedSwitch>(ctx, roots, facts, ring_spec(options.reports));
}

uint64_t SchedSwitch::preemptions() const noexcept { return detail::ring_count(state_); }

::fixy::mmap::SharedView<const TimelineSchedEvent> SchedSwitch::timeline_view(this SchedSwitch const& self
                                                                              CRUCIBLE_LIFETIMEBOUND) noexcept {
    return detail::ring_events(OwnerKey{}, self.state_);
}

uint64_t SchedSwitch::timeline_write_index() const noexcept { return detail::ring_write_index(state_); }

uint64_t SchedSwitch::timeline_dropped() const noexcept { return detail::ring_dropped(state_); }

::fixy::MaxBounded<8, std::size_t> SchedSwitch::attached_programs() const noexcept {
    return detail::attached_programs(state_);
}

::fixy::MaxBounded<8, std::size_t> SchedSwitch::attach_failures() const noexcept {
    return detail::attach_failures(state_);
}

SchedSwitch::Snapshot SchedSwitch::snapshot() const noexcept {
    return Snapshot{
        .preemptions = preemptions(),
        .timeline_index = timeline_write_index(),
    };
}

}  // namespace crucible::perf
