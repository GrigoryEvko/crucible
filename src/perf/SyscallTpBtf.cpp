#include <crucible/perf/SyscallTpBtf.h>

#include <crucible/perf/detail/BpfHub.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf {

// The tag of the mapping of the facade.  The mapping takes the singleton
// root of the tag, so the tag has a stable identity and external linkage.
struct SyscallTpBtfRingTag {};

struct SyscallTpBtf::State : detail::RingState<SyscallTpBtfRingTag, TimelineSyscallEvent> {};

SyscallTpBtf::SyscallTpBtf(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
SyscallTpBtf::SyscallTpBtf(SyscallTpBtf&&) noexcept = default;
SyscallTpBtf& SyscallTpBtf::operator=(SyscallTpBtf&&) noexcept = default;
SyscallTpBtf::~SyscallTpBtf() = default;

namespace {

[[nodiscard]] detail::RingSpec ring_spec(LoadReports reports) noexcept {
    // The attach is all-or-nothing.  With sys_enter attached but sys_exit
    // missing, every recorded start entry stays unconsumed until the LRU
    // hash map evicts it.
    return detail::RingSpec{
        .load = {.facade = "syscall_tp_btf",
                 .bytecode = detail::syscall_tp_btf_bpf_object(),
                 .load_advice = "(apply CAP_BPF+CAP_PERFMON+CAP_DAC_READ_SEARCH; kernel < 5.5, "
                                "CONFIG_DEBUG_INFO_BTF=n, or verifier rejected)",
                 .min_attached = 2,
                 .attach_advice = "expected 2 tp_btf attachments (sys_enter and sys_exit), got fewer (kernel "
                                  "missing BTF for sys_enter or sys_exit, or partial CAP_BPF rejection)",
                 .reports = reports},
        .timeline_map = "syscall_timeline",
        .counter_map = "total_syscalls",
    };
}

}  // namespace

::fixy::Option<SyscallTpBtf> load_syscall_tp_btf(::fixy::InitLoadCtx const& ctx, LoadOptions const& options) noexcept {
    return detail::load_ring<SyscallTpBtf>(ctx, ring_spec(options.reports));
}

::fixy::Option<SyscallTpBtf> detail::load_syscall_tp_btf_against(::fixy::InitLoadCtx const& ctx, LoadFacts const& facts,
                                                                 LoadOptions const& options) noexcept {
    return load_ring<SyscallTpBtf>(ctx, facts, ring_spec(options.reports));
}

uint64_t SyscallTpBtf::total_syscalls() const noexcept { return detail::ring_count(state_); }

::fixy::mmap::SharedView<const TimelineSyscallEvent> SyscallTpBtf::timeline_view(this SyscallTpBtf const& self
                                                                                 CRUCIBLE_LIFETIMEBOUND) noexcept {
    return detail::ring_events(OwnerKey{}, self.state_);
}

uint64_t SyscallTpBtf::timeline_write_index() const noexcept { return detail::ring_write_index(state_); }

uint64_t SyscallTpBtf::timeline_dropped() const noexcept { return detail::ring_dropped(state_); }

::fixy::Refined<::fixy::bounded_above<8>, std::size_t> SyscallTpBtf::attached_programs() const noexcept {
    return detail::attached_programs(state_);
}

::fixy::Refined<::fixy::bounded_above<8>, std::size_t> SyscallTpBtf::attach_failures() const noexcept {
    return detail::attach_failures(state_);
}

::fixy::Result<CountRange, ::foundation::os::Errno> SyscallTpBtf::count_since_(SkippedRunsKey key,
                                                                               uint64_t older) const noexcept {
    return detail::ring_count_since(state_, key, older);
}

SyscallTpBtf::Snapshot SyscallTpBtf::snapshot() const noexcept {
    return Snapshot{
        .total_syscalls = total_syscalls(),
        .timeline_index = timeline_write_index(),
    };
}

}  // namespace crucible::perf
