#include <crucible/perf/SenseHub.h>

#include <crucible/perf/detail/BpfHub.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf {

// The tag of the mapping of the facade.  The mapping takes the singleton
// root of the tag, so the tag has a stable identity and external linkage.
struct SenseHubCountersTag {};

struct SenseHub::State : ::foundation::NonMovable<SenseHub::State> {
    static constexpr int kMaxLinks = 64;

    detail::BpfObject<kMaxLinks> object{};
    ::fixy::Option<detail::ReadOnlyMapping<SenseHubCountersTag>> counters{};
};

SenseHub::SenseHub(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
SenseHub::SenseHub(SenseHub&&) noexcept = default;
SenseHub& SenseHub::operator=(SenseHub&&) noexcept = default;
SenseHub::~SenseHub() = default;

namespace {

// Loads the object against the type records of kernel, attaches its programs and
// maps the counters.  False means that the facade is unavailable, and the reason
// is already reported.
[[nodiscard]] bool fill_state(detail::FacadeDoor::State<SenseHub>& state, ::fixy::InitLoadCtx const& ctx,
                              ::foundation::os::RootSetRef const& roots, detail::KernelRecords const& kernel,
                              LoadOptions const& options) noexcept {
    const detail::LoadSpec spec{
        .facade = "BPF sense hub",
        .bytecode = detail::sense_hub_bpf_object(),
        .attach_advice = "no programs attached (apply CAP_BPF+CAP_PERFMON+CAP_DAC_READ_SEARCH; kernel missing "
                         "every tracepoint, or lacking CAP_PERFMON or CAP_DAC_READ_SEARCH)",
        .reports = options.reports,
    };
    if (!state.object.load(ctx, roots, kernel, spec)) return false;
    state.counters = detail::map_array<SenseHubCountersTag>(ctx, state.object, spec, "counters",
                                                            ::fixy::ByteCount{NUM_COUNTERS * sizeof(uint64_t)});
    if (state.counters.is_none()) return false;
    state.object.report_partial(spec.reports, spec.facade);
    return true;
}

}  // namespace

::fixy::Option<SenseHub> load_sense_hub(::fixy::InitLoadCtx const& ctx, ::foundation::os::RootSetRef const& roots,
                                        LoadOptions const& options) noexcept {
    using State = detail::FacadeDoor::State<SenseHub>;
    return detail::FacadeDoor::load_alone<SenseHub>(
        ctx, [&ctx, &roots, options](State& state, detail::KernelRecords const& kernel) noexcept {
            return fill_state(state, ctx, roots, kernel, options);
        });
}

::fixy::Option<SenseHub> detail::load_sense_hub_against(::fixy::InitLoadCtx const& ctx,
                                                        ::foundation::os::RootSetRef const& roots, KernelRef kernel,
                                                        LoadOptions const& options) noexcept {
    return FacadeDoor::load<SenseHub>(ctx,
                                      [&ctx, &roots, kernel, options](FacadeDoor::State<SenseHub>& state) noexcept {
                                          return fill_state(state, ctx, roots, *kernel, options);
                                      });
}

Snapshot SenseHub::read(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
    Snapshot snapshot{};
    // The BPF producer bumps each counter with a full-barrier add, so an
    // acquire load here makes every kernel-side store that precedes a bump
    // visible, and stops the compiler hoisting later reads above it.
    // view_at of the mapping checks the bounds and the alignment, and it
    // starts the lifetime of the counters.  The mapping is shared, so the
    // view is a SharedView, and each read of a counter is an acquire load.
    auto const read_counters = [&snapshot](detail::ReadOnlyMapping<SenseHubCountersTag> const& mapped) noexcept {
        for (::fixy::mmap::SharedView<uint64_t const, NUM_COUNTERS> const counters :
             mapped.template view_at<uint64_t const, NUM_COUNTERS>(0)) {
            for (::fixy::Index<NUM_COUNTERS> const i : counters.indices()) {
                snapshot.counters.set(i, counters.load_acquire(i));
            }
        }
    };
    state_.match(
        [&read_counters](::fixy::Box<State> const& state) noexcept {
            ::foundation::core::with_view(state, [&read_counters](State const& held) noexcept {
                held.counters.match(read_counters, []() noexcept {});
            });
        },
        []() noexcept {});
    return snapshot;
}

::fixy::Option<::fixy::mmap::SharedView<uint64_t const, NUM_COUNTERS>>
SenseHub::counters_view(this SenseHub const& self CRUCIBLE_LIFETIMEBOUND,
                        ::foundation::effects::cap::Nondet /*nondet*/) noexcept {
    using Counters = ::fixy::Option<::fixy::mmap::SharedView<uint64_t const, NUM_COUNTERS>>;
    return self.state_.match(
        [](::fixy::Box<State> const& state) noexcept {
            State const& held = borrow_owned(OwnerKey{}, state);
            return held.counters.match(
                [](detail::ReadOnlyMapping<SenseHubCountersTag> const& mapped) noexcept {
                    return mapped.template view_at<uint64_t const, NUM_COUNTERS>(0);
                },
                []() noexcept { return Counters{::fixy::none}; });
        },
        []() noexcept { return Counters{::fixy::none}; });
}

::fixy::Refined<::fixy::bounded_above<64>, std::size_t> SenseHub::attached_programs() const noexcept {
    return detail::attached_programs(state_);
}

::fixy::Refined<::fixy::bounded_above<64>, std::size_t> SenseHub::attach_failures() const noexcept {
    return detail::attach_failures(state_);
}

}  // namespace crucible::perf
