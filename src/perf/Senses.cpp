#include <crucible/perf/Senses.h>

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
#include <crucible/perf/detail/BpfHub.h>
#endif

#include <utility>

namespace crucible::perf {

namespace {

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
// A borrow of the facade that option holds, or none when it holds none.
template <class Facade>
[[nodiscard]] ::fixy::Option<::fixy::Ref<Facade const>> borrow_of(::fixy::Option<Facade> const& option
                                                                  CRUCIBLE_LIFETIMEBOUND) noexcept {
    using Borrow = ::fixy::Option<::fixy::Ref<Facade const>>;
    return option.match(
        [](Facade const& facade) noexcept { return Borrow::some(::fixy::erase_brand(::fixy::to(facade))); },
        [] noexcept { return Borrow{::fixy::none}; });
}
template <class Facade>
void borrow_of(::fixy::Option<Facade> const&&) =
    delete("the Ref borrows the facade, and a temporary Option ends with the full expression");
#endif

}  // namespace

Senses::Senses(::fixy::Option<State> state) noexcept : state_{std::move(state)} {}

Senses::Senses(Senses&&) noexcept = default;

Senses& Senses::operator=(Senses&& other) noexcept {
    if (this != &other) {
        state_ = std::move(other.state_);
    }
    return *this;
}

Senses::~Senses() noexcept = default;

// The startup load context admits every subprogram load below.  Its row
// carries Block, and each load waits in the kernel for the verifier.
//
// A build with no BPF substrate has no facade to load.  The load then gives
// a Senses that attaches nothing, and each accessor gives none.

Senses Senses::load_subset(::fixy::InitLoadCtx const& init, ::foundation::os::RootSetRef const& roots, SensesMask which,
                           LoadOptions const& options) noexcept {
    // State is stack-constructed.  A noexcept load path must not allocate: a
    // failed allocation under memory pressure would degrade silently into an
    // all-false coverage report.
    State state{};

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    // A mask of no facade reads no facts of a load.
    if (!which.any()) return Senses{::fixy::Option<State>::some(std::move(state))};
    state = detail::with_load_facts(init, [&init, &roots, which, &options](detail::LoadFacts const& facts) noexcept {
        State loaded{};
        if (which.sense_hub) loaded.sense_hub = detail::load_sense_hub_against(init, roots, facts, options);
        if (which.sched_switch) loaded.sched_switch = detail::load_sched_switch_against(init, roots, facts, options);
        if (which.pmu_sample) loaded.pmu_sample = detail::load_pmu_sample_against(init, facts, options);
        if (which.lock_contention) {
            loaded.lock_contention = detail::load_lock_contention_against(init, roots, facts, options);
        }
        if (which.syscall_latency) {
            loaded.syscall_latency = detail::load_syscall_latency_against(init, roots, facts, options);
        }
        if (which.sched_tp_btf) loaded.sched_tp_btf = detail::load_sched_tp_btf_against(init, facts, options);
        if (which.syscall_tp_btf) loaded.syscall_tp_btf = detail::load_syscall_tp_btf_against(init, facts, options);
        if (which.steal_clock) loaded.steal_clock = detail::load_steal_clock_against(init, facts, options);
        return loaded;
    });
#else
    static_cast<void>(init);
    static_cast<void>(roots);
    static_cast<void>(which);
    static_cast<void>(options);
#endif

    return Senses{::fixy::Option<State>::some(std::move(state))};
}

Senses Senses::load_all(::fixy::InitLoadCtx const& init, ::foundation::os::RootSetRef const& roots,
                        LoadOptions const& options) noexcept {
    return load_subset(init, roots, SensesMask::all(), options);
}

::fixy::Option<::fixy::Ref<SenseHub const>> Senses::sense_hub() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<SenseHub const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.sense_hub); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

::fixy::Option<::fixy::Ref<SchedSwitch const>> Senses::sched_switch() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<SchedSwitch const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.sched_switch); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

::fixy::Option<::fixy::Ref<PmuSample const>> Senses::pmu_sample() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<PmuSample const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.pmu_sample); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

::fixy::Option<::fixy::Ref<LockContention const>> Senses::lock_contention() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<LockContention const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.lock_contention); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

::fixy::Option<::fixy::Ref<SyscallLatency const>> Senses::syscall_latency() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<SyscallLatency const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.syscall_latency); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

::fixy::Option<::fixy::Ref<SchedTpBtf const>> Senses::sched_tp_btf() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<SchedTpBtf const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.sched_tp_btf); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

::fixy::Option<::fixy::Ref<SyscallTpBtf const>> Senses::syscall_tp_btf() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<SyscallTpBtf const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.syscall_tp_btf); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

::fixy::Option<::fixy::Ref<StealClock const>> Senses::steal_clock() const& noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    using Borrow = ::fixy::Option<::fixy::Ref<StealClock const>>;
    return state_.match([](State const& state) noexcept { return borrow_of(state.steal_clock); },
                        []() noexcept { return Borrow{::fixy::none}; });
#else
    return ::fixy::none;
#endif
}

CoverageReport Senses::coverage() const noexcept {
    CoverageReport report{};
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    state_.match(
        [&report](State const& state) noexcept {
            report.sense_hub_attached = state.sense_hub.is_some();
            report.sched_switch_attached = state.sched_switch.is_some();
            report.pmu_sample_attached = state.pmu_sample.is_some();
            report.lock_contention_attached = state.lock_contention.is_some();
            report.syscall_latency_attached = state.syscall_latency.is_some();
            report.sched_tp_btf_attached = state.sched_tp_btf.is_some();
            report.syscall_tp_btf_attached = state.syscall_tp_btf.is_some();
            report.steal_clock_attached = state.steal_clock.is_some();
        },
        []() noexcept {});
#endif
    return report;
}

}  // namespace crucible::perf
