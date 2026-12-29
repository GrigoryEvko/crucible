#include <crucible/perf/StealClock.h>

#include <crucible/perf/detail/BpfHub.h>

#include <fixy/os/Bpf.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf {

namespace {

// The one program of the object.
constexpr ::fixy::TextView kProgramName = "read_steal_clock";

}  // namespace

struct StealClock::State : ::foundation::NonMovable<StealClock::State> {
    static constexpr int kMaxLinks = 1;

    detail::BpfObject<kMaxLinks> object{};
};

StealClock::StealClock(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
StealClock::StealClock(StealClock&&) noexcept = default;
StealClock& StealClock::operator=(StealClock&&) noexcept = default;
StealClock::~StealClock() = default;

namespace {

// Loads the object against the type records of kernel.  False means that the
// facade is unavailable, and the reason is already reported.
[[nodiscard]] bool fill_state(detail::FacadeDoor::State<StealClock>& state, ::fixy::InitLoadCtx const& ctx,
                              detail::LoadFacts const& facts, LoadOptions const& options) noexcept {
    // A syscall program attaches to nothing, so the load stops after the
    // load of the object, and the facade needs no link.
    const detail::LoadSpec spec{
        .facade = "steal clock",
        .bytecode = detail::steal_clock_bpf_object(),
        .load_advice = "(apply CAP_BPF+CAP_PERFMON; the kernel shares no record of KVM steal time, as on bare "
                       "metal, on another hypervisor or on aarch64, or the verifier rejected the program)",
        .min_attached = 0,
        .watches = detail::Watches::no_process,
        .reports = options.reports,
    };
    if (!state.object.open_and_load(ctx, facts, spec)) return false;
    if (state.object.find_program(kProgramName).is_some()) return true;
    detail::report_unavailable(spec.reports, spec.facade, kProgramName,
                               "program not found in object (bytecode and header out of sync; rebuild)");
    return false;
}

}  // namespace

::fixy::Option<StealClock> load_steal_clock(::fixy::InitLoadCtx const& ctx, LoadOptions const& options) noexcept {
    using State = detail::FacadeDoor::State<StealClock>;
    return detail::FacadeDoor::load_alone<StealClock>(
        ctx, [&ctx, options](State& state, detail::LoadFacts const& facts) noexcept {
            return fill_state(state, ctx, facts, options);
        });
}

::fixy::Option<StealClock> detail::load_steal_clock_against(::fixy::InitLoadCtx const& ctx, LoadFacts const& facts,
                                                            LoadOptions const& options) noexcept {
    return FacadeDoor::load<StealClock>(ctx, [&ctx, &facts, options](FacadeDoor::State<StealClock>& state) noexcept {
        return fill_state(state, ctx, facts, options);
    });
}

namespace {

using CpuPlace = ::fixy::Index<kStealClockMaxCpus>;

// The CPUs of one read, by value, so the body of the read of the state holds
// no borrow.
using CpuList = ::fixy::FixedList<::fixy::CpuIndex, kStealClockMaxCpus>;

// The steal of each CPU of cpus after one test run of the program of object.
// Complexity: linear in the CPUs.
[[nodiscard]] ::fixy::Result<StealReading, StealReadError>
read_cpus(StealReadKey key, detail::BpfObject<1> const& object, CpuList const& cpus) noexcept {
    CRUCIBLE_LET_ELSE(program, object.find_program(kProgramName), ::fixy::err(StealReadError::test_run_failed));
    StealClockArgs args{};
    args.count = ::fixy::saturating_narrow<std::uint32_t>(cpus.size());
    for (CpuPlace const place : ::fixy::IndexRange<kStealClockMaxCpus>{}) {
        if (place.raw() >= cpus.size()) break;
        args.cpus.set(place, cpus.view().get(place.raw()).expect("the test above found the CPU")->raw());
    }
    if (::fixy::bpf::run_bpf_program(key, program, args).is_err()) {
        return ::fixy::err(StealReadError::test_run_failed);
    }
    StealReading reading{};
    for (CpuPlace const place : ::fixy::IndexRange<kStealClockMaxCpus>{}) {
        if (place.raw() >= cpus.size()) break;
        ::fixy::CpuIndex const cpu = *cpus.view().get(place.raw()).expect("the test above found the CPU");
        (void)reading.append(
            CoreSteal{.cpu = cpu,
                      .state = ::fixy::enum_from<StealState>(args.states.at(place)).value_or(StealState::torn),
                      .steal_ns = args.steal_ns.at(place)});
    }
    return reading;
}

}  // namespace

::fixy::Result<StealReading, StealReadError>
StealClock::read_(StealReadKey key, ::fixy::View<::fixy::CpuIndex const> cpus) const noexcept {
    using Read = ::fixy::Result<StealReading, StealReadError>;
    if (cpus.size() > kStealClockMaxCpus) return ::fixy::err(StealReadError::too_many_cpus);
    CpuList listed{};
    for (::fixy::CpuIndex const cpu : cpus) {
        (void)listed.append(cpu);
    }
    return detail::read_held(
        state_, Read{::fixy::err(StealReadError::moved_from)},
        [key, listed](State const& held) noexcept -> Read { return read_cpus(key, held.object, listed); });
}

}  // namespace crucible::perf
