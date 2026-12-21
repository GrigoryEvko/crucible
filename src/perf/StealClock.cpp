#include <crucible/perf/StealClock.h>

#include <crucible/perf/detail/BpfHub.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf {

namespace {

struct ProgramSource {};

// The descriptor of the loaded program, which the test run of each read
// names.  A state that has no program holds -1.
using ProgramFd = ::fixy::Tagged<int, ProgramSource>;

}  // namespace

struct StealClock::State : ::foundation::NonMovable<StealClock::State> {
    static constexpr int kMaxLinks = 1;

    detail::BpfObject<kMaxLinks> object{};
    ProgramFd program = ::fixy::mint_tagged<ProgramSource>(-1);
};

StealClock::StealClock(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
StealClock::StealClock(StealClock&&) noexcept = default;
StealClock& StealClock::operator=(StealClock&&) noexcept = default;
StealClock::~StealClock() = default;

::fixy::Option<StealClock> load_steal_clock(::fixy::InitLoadCtx const& ctx, LoadOptions const& options) noexcept {
    constexpr detail::ForeignName facade = CRUCIBLE_PERF_FOREIGN_NAME("steal clock");
    // A syscall program attaches to nothing, so the load stops after the
    // load of the object, and the facade needs no link.
    const detail::LoadSpec spec{
        .facade = facade,
        .object_name = CRUCIBLE_PERF_FOREIGN_NAME("crucible_steal_clock"),
        .bytecode = detail::steal_clock_bpf_object(),
        .load_advice = "(apply CAP_BPF+CAP_PERFMON; the kernel shares no record of KVM steal time, as on bare "
                       "metal, on another hypervisor or on aarch64, or the verifier rejected the program)",
        .min_attached = 0,
        .reports = options.reports,
    };
    using State = detail::FacadeDoor::State<StealClock>;
    return detail::FacadeDoor::load<StealClock>(ctx, [&ctx, &facade, &spec](State& state) noexcept {
        if (!state.object.open_and_load(ctx, spec)) return false;
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[libbpf-steal-program]: libbpf gives the program as a raw pointer of C")
        bpf_program* const program = state.object.find_program("read_steal_clock");
        int const descriptor = program == nullptr ? -1 : bpf_program__fd(program);
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        if (descriptor < 0) {
            detail::report_unavailable(spec.reports, facade.text, "read_steal_clock",
                                       "program not found in object (bytecode and header out of sync; rebuild)");
            return false;
        }
        state.program = ::fixy::mint_tagged<ProgramSource>(descriptor);
        return true;
    });
}

namespace {

using CpuPlace = ::fixy::Index<kStealClockMaxCpus>;

// One test run of the program over the context.  False when the bpf system
// call fails.
[[nodiscard]] bool run_program(ProgramFd program, StealClockArgs& args) noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[bpf-test-run-context]: the test run of libbpf takes the context as a pointer of C and its size")
    LIBBPF_OPTS(bpf_test_run_opts, opts, .ctx_in = &args, .ctx_size_in = sizeof(StealClockArgs));
    int const result = bpf_prog_test_run_opts(program.value(), &opts);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return result == 0;
}

// The CPUs of one read, by value, so the body of the read of the state holds
// no borrow.
using CpuList = ::fixy::FixedList<::fixy::CpuIndex, kStealClockMaxCpus>;

// The steal of each CPU of cpus after one test run of program.  Complexity:
// linear in the CPUs.
[[nodiscard]] ::fixy::Result<StealReading, StealReadError> read_cpus(ProgramFd program, CpuList const& cpus) noexcept {
    StealClockArgs args{};
    args.count = ::fixy::saturating_narrow<std::uint32_t>(cpus.size());
    for (CpuPlace const place : ::fixy::IndexRange<kStealClockMaxCpus>{}) {
        if (place.raw() >= cpus.size()) break;
        args.cpus.set(place, cpus.view().get(place.raw()).expect("the test above found the CPU")->raw());
    }
    if (!run_program(program, args)) return ::fixy::err(StealReadError::test_run_failed);
    StealReading reading{};
    for (CpuPlace const place : ::fixy::IndexRange<kStealClockMaxCpus>{}) {
        if (place.raw() >= cpus.size()) break;
        ::fixy::CpuIndex const cpu = *cpus.view().get(place.raw()).expect("the test above found the CPU");
        (void)reading.append(
            CoreSteal{.cpu = cpu, .state = args.states.at(place), .steal_ns = args.steal_ns.at(place)});
    }
    return reading;
}

}  // namespace

::fixy::Result<StealReading, StealReadError>
StealClock::read(::fixy::View<::fixy::CpuIndex const> cpus,
                 ::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
    using Read = ::fixy::Result<StealReading, StealReadError>;
    if (cpus.size() > kStealClockMaxCpus) return ::fixy::err(StealReadError::too_many_cpus);
    CpuList listed{};
    for (::fixy::CpuIndex const cpu : cpus) {
        (void)listed.append(cpu);
    }
    return detail::read_held(state_, Read{::fixy::err(StealReadError::moved_from)},
                             [listed](State const& held) noexcept -> Read { return read_cpus(held.program, listed); });
}

}  // namespace crucible::perf
