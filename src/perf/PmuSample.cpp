#include <crucible/perf/PmuSample.h>

#include <crucible/perf/detail/BpfHub.h>

#include <fixy/Core.h>
#include <fixy/Qtt.h>
#include <fixy/os/PerfEvent.h>
#include <fixy/os/Process.h>
#include <foundation/Pinned.h>
#include <foundation/core/Array.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <utility>

namespace crucible::perf {

// The tag of the mapping of the facade.  The mapping takes the singleton
// root of the tag, so the tag has a stable identity and external linkage.
struct PmuSampleRingTag {};

namespace {

using PmuSampleRing = detail::RingLayout<PmuSampleHeader, PmuSampleEvent, PMU_SAMPLE_CAPACITY>;

// The class of the period of an event.  The options of a load can give the
// period of each class (PmuPeriods of crucible/perf/LoadOptions.h).
enum class PeriodClass : uint8_t {
    hardware,
    software,
    dynamic,
};

// The period of the options for the class of an event, or the default
// period of the event when the options give no period for its class.
[[nodiscard]] uint64_t resolve_period(PeriodClass period_class, uint64_t default_period,
                                      PmuPeriods const& periods) noexcept {
    using ::foundation::core::NonZeroCount;
    auto const period_or_default = [default_period](::fixy::Option<NonZeroCount> const& period) noexcept {
        return period.match([](NonZeroCount value) noexcept { return uint64_t{value.raw()}; },
                            [default_period] noexcept { return default_period; });
    };
    switch (period_class) {
        case PeriodClass::dynamic:
            return period_or_default(periods.dynamic);
        case PeriodClass::software:
            return period_or_default(periods.software);
        case PeriodClass::hardware:
        default:
            return period_or_default(periods.hardware);
    }
}

// The characters of text before its first newline.
[[nodiscard]] ::fixy::TextView first_line(::fixy::TextView text) noexcept {
    std::size_t const newline = ::fixy::find(text, '\n').value_or(text.size());
    return text.window(0, newline).value_or(::fixy::TextView{});
}

using ::foundation::os::Errno;

[[nodiscard]] EventAttach refused_with(Errno error) noexcept {
    return EventAttach{.error = error, .reach = EventReach::refused};
}

// What an error of the open of an event tells: these four name a host with no such
// unit, and each other one is a refusal.
[[nodiscard]] EventAttach attach_of_open_error(Errno error) noexcept {
    bool const has_no_unit =
        error == Errno::enoent || error == Errno::enodev || error == Errno::enxio || error == Errno::eopnotsupp;
    return has_no_unit ? EventAttach{.error = error, .reach = EventReach::no_unit} : refused_with(error);
}

// An IBS event carries a dynamic PMU type id that the kernel allocates at
// boot when the driver registers, and publishes through sysfs.  A system
// without that driver has no such file.
[[nodiscard]] ::fixy::Result<uint32_t, EventAttach>
read_dynamic_pmu_type(::fixy::InitLoadCtx const& ctx, ::foundation::os::AbsoluteCText path) noexcept {
    ::fixy::FixedText<32> text{};
    CRUCIBLE_TRY(_,
                 ::foundation::os::read_file(ctx.cap().io, ctx.cap().block, path, text).map_err(attach_of_open_error));
    return ::fixy::parse<uint32_t>(first_line(text.view())).ok().ok_or(refused_with(Errno::einval));
}

struct PmuEventSpec {
    PmuEventType type{};
    ::fixy::TextView prog_name{};
    // The event of a fixed PMU.  A dynamic event takes its type from sysfs
    // at the load, and its config is zero.
    ::fixy::perf::Event event{};
    PeriodClass period_class = PeriodClass::hardware;
    uint64_t sample_period = 0;
    bool is_dynamic = false;
    // The sysfs file of the type id of a dynamic PMU, for a dynamic event.
    ::foundation::os::AbsoluteCText dynamic_path{};
    ::fixy::TextView friendly_name{};
};

// One row for each perf_event program in the BPF object.  Each row settles
// once, so the object holds one link slot for each row, and settle() never sees
// an outcome past its bound.
constexpr int kEventLinks = 8;

constexpr ::fixy::FixedArray<PmuEventSpec, static_cast<std::size_t>(kEventLinks)> kEventSpecs{
    PmuEventSpec{
        .type = PmuEventType::LlcMiss,
        .prog_name = "pmu_llc",
        .event = ::fixy::perf::cache_read_miss(::fixy::perf::Cache::last_level),
        .sample_period = 10000,
        .friendly_name = "LLC-miss",
    },
    PmuEventSpec{
        .type = PmuEventType::BranchMiss,
        .prog_name = "pmu_branch",
        .event = ::fixy::perf::hardware_event(::fixy::perf::HardwareEvent::branch_misses),
        .sample_period = 10000,
        .friendly_name = "branch-miss",
    },
    PmuEventSpec{
        .type = PmuEventType::DtlbMiss,
        .prog_name = "pmu_dtlb",
        .event = ::fixy::perf::cache_read_miss(::fixy::perf::Cache::data_tlb),
        .sample_period = 10000,
        .friendly_name = "DTLB-miss",
    },
    PmuEventSpec{
        .type = PmuEventType::IbsOp,
        .prog_name = "pmu_ibs_op",
        .period_class = PeriodClass::dynamic,
        .sample_period = 100000,
        .is_dynamic = true,
        .dynamic_path = "/sys/bus/event_source/devices/ibs_op/type",
        .friendly_name = "IBS-op",
    },
    PmuEventSpec{
        .type = PmuEventType::IbsFetch,
        .prog_name = "pmu_ibs_fetch",
        .period_class = PeriodClass::dynamic,
        .sample_period = 100000,
        .is_dynamic = true,
        .dynamic_path = "/sys/bus/event_source/devices/ibs_fetch/type",
        .friendly_name = "IBS-fetch",
    },
    PmuEventSpec{
        .type = PmuEventType::MajorPageFault,
        .prog_name = "pmu_sw_pagefault_maj",
        .event = ::fixy::perf::software_event(::fixy::perf::SoftwareEvent::major_page_faults),
        .period_class = PeriodClass::software,
        .sample_period = 1,
        .friendly_name = "major-pagefault",
    },
    PmuEventSpec{
        .type = PmuEventType::CpuMigration,
        .prog_name = "pmu_sw_cpu_migration",
        .event = ::fixy::perf::software_event(::fixy::perf::SoftwareEvent::cpu_migrations),
        .period_class = PeriodClass::software,
        .sample_period = 1,
        .friendly_name = "cpu-migration",
    },
    // The alignment-fault counter reports events only on an architecture
    // that raises them.  x86-64 always reads back zero.
    PmuEventSpec{
        .type = PmuEventType::AlignmentFault,
        .prog_name = "pmu_sw_alignment_fault",
        .event = ::fixy::perf::software_event(::fixy::perf::SoftwareEvent::alignment_faults),
        .period_class = PeriodClass::software,
        .sample_period = 1,
        .friendly_name = "alignment-fault",
    },
};

}  // namespace

// Each event type has exactly one row, so attach_of finds each type.
namespace {
consteval bool has_one_row_for_each_type() {
    constexpr ::foundation::reflect::ReflectionList types =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^PmuEventType));
    for (std::size_t place = 0; place < types.size(); ++place) {
        PmuEventType const type = std::meta::extract<PmuEventType>(types[place]);
        std::size_t rows = 0;
        for (PmuEventSpec const& spec : kEventSpecs)
            if (spec.type == type) ++rows;
        if (rows != 1) return false;
    }
    return types.size() == kEventSpecs.size();
}
static_assert(has_one_row_for_each_type(), "each event type needs exactly one row of kEventSpecs");
}  // namespace

// The object owns the event of each attached program.
struct PmuSample::State : ::foundation::NonMovable<PmuSample::State> {
    static constexpr int kMaxLinks = kEventLinks;

    detail::BpfObject<kMaxLinks> object{};
    // What the load reached for each row of kEventSpecs.
    ::fixy::FixedArray<EventAttach, static_cast<std::size_t>(kEventLinks)> attaches{};
    ::fixy::Option<detail::ReadOnlyMapping<PmuSampleRingTag>> timeline{};
};

PmuSample::PmuSample(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
PmuSample::PmuSample(PmuSample&&) noexcept = default;
PmuSample& PmuSample::operator=(PmuSample&&) noexcept = default;
PmuSample::~PmuSample() = default;

namespace {

// Opens the event of spec for process, and attaches the program of spec to it.  Most
// events count user space alone, which saves the run of the program for the kernel.
// The program drops the kernel addresses of an event that counts both spaces.  The
// event follows the first thread of the process on every CPU that the kernel
// schedules it on.
[[nodiscard]] ::fixy::Result<detail::AttachedProgram, EventAttach>
attach_event(::fixy::InitLoadCtx const& ctx, detail::BpfObject<kEventLinks> const& object, PmuEventSpec const& spec,
             PmuPeriods const& periods, ::fixy::process::ProcessId process) noexcept {
    ::fixy::perf::Event event = spec.event;
    if (spec.is_dynamic) {
        CRUCIBLE_TRY(type, read_dynamic_pmu_type(ctx, spec.dynamic_path));
        event = ::fixy::perf::dynamic_event(::fixy::perf::PmuType{type});
    }
    ::fixy::perf::SamplePeriod const period{resolve_period(spec.period_class, spec.sample_period, periods)};
    CRUCIBLE_TRY(opened, ::fixy::perf::mint_perf_event(ctx, event, period, process).map_err(attach_of_open_error));
    return object.attach_to_event(ctx, spec.prog_name, std::move(opened).consume()).map_err(refused_with);
}

// Loads the object, opens one perf event for each spec, attaches the
// program of each event, and maps the sample ring.  False means that the
// facade is unavailable, and the reason is already reported.
[[nodiscard]] bool fill_state(detail::FacadeDoor::State<PmuSample>& loaded, ::fixy::InitLoadCtx const& ctx,
                              detail::LoadFacts const& facts, LoadOptions const& options) noexcept {
    // A perf_event program needs no tracepoint probe.  The verifier does
    // not care whether the PMU exists, and the open of its event reports an
    // unavailable one.
    const detail::LoadSpec spec{
        .facade = "pmu_sample",
        .bytecode = detail::pmu_sample_bpf_object(),
        .load_advice = "(apply CAP_BPF+CAP_PERFMON; verifier rejected, missing CAP_BPF, or kernel too old)",
        .attach_advice = "no perf_event programs attached (apply CAP_PERFMON; kernel.perf_event_paranoid > 2 "
                         "blocks unprivileged use)",
        .reports = options.reports,
    };
    if (!loaded.object.open_and_load(ctx, facts, spec)) return false;

    // perf_event_open reads the id in the pid namespace of the caller, so it takes
    // the id of getpid and not the global id.
    ::fixy::process::ProcessId const process = ::fixy::process::current_process(ctx);

    // A failure below is per event type rather than fatal.  A machine without
    // the IBS driver has no dynamic type, and a restrictive
    // perf_event_paranoid setting blocks the hardware events while still
    // permitting the software ones.
    for (auto const row : kEventSpecs.indices()) {
        PmuEventSpec const& event = kEventSpecs.at(row);
        ::fixy::Result<detail::AttachedProgram, EventAttach> outcome =
            attach_event(ctx, loaded.object, event, options.pmu_periods, process);
        EventAttach const attach = outcome.err().value_or(EventAttach{.error = Errno{}, .reach = EventReach::attached});
        loaded.attaches.set(row, attach);
        if (detail::reports_each_step(options.reports)) {
            ::fixy::report(::fixy::Sink::Err, "[crucible::perf] pmu_sample {}: error {}\n", event.friendly_name,
                           ::foundation::os::error_number(attach.error));
        }
        static_cast<void>(loaded.object.settle(
            ctx.cap().alloc, std::move(outcome).map_err([](EventAttach refusal) noexcept { return refusal.error; })));
    }

    if (!loaded.object.require_attached(spec)) return false;
    loaded.timeline =
        detail::map_array<PmuSampleRingTag>(ctx, loaded.object, spec, "pmu_sample_buf", PmuSampleRing::bytes);
    if (loaded.timeline.is_none()) return false;
    loaded.object.report_partial(spec.reports, spec.facade);
    return true;
}

}  // namespace

::fixy::Option<PmuSample> load_pmu_sample(::fixy::InitLoadCtx const& ctx, LoadOptions const& options) noexcept {
    using State = detail::FacadeDoor::State<PmuSample>;
    return detail::FacadeDoor::load_alone<PmuSample>(
        ctx, [&ctx, options](State& state, detail::LoadFacts const& facts) noexcept {
            return fill_state(state, ctx, facts, options);
        });
}

::fixy::Option<PmuSample> detail::load_pmu_sample_against(::fixy::InitLoadCtx const& ctx, LoadFacts const& facts,
                                                          LoadOptions const& options) noexcept {
    return FacadeDoor::load<PmuSample>(ctx, [&ctx, &facts, options](FacadeDoor::State<PmuSample>& state) noexcept {
        return fill_state(state, ctx, facts, options);
    });
}

::fixy::mmap::SharedView<const PmuSampleEvent> PmuSample::timeline_view(this PmuSample const& self
                                                                        CRUCIBLE_LIFETIMEBOUND) noexcept {
    return detail::view_held(OwnerKey{}, self.state_, ::fixy::mmap::SharedView<const PmuSampleEvent>{},
                             [](State const& state) noexcept { return PmuSampleRing::events(state.timeline); });
}

uint64_t PmuSample::timeline_write_index() const noexcept {
    return detail::read_held(state_, uint64_t{0},
                             [](State const& state) noexcept { return PmuSampleRing::write_index(state.timeline); });
}

uint64_t PmuSample::timeline_dropped() const noexcept {
    return detail::read_held(state_, uint64_t{0},
                             [](State const& state) noexcept { return PmuSampleRing::dropped(state.timeline); });
}

EventAttach PmuSample::attach_of(PmuEventType type) const noexcept {
    return detail::read_held(state_, EventAttach{}, [type](State const& state) noexcept {
        for (auto const row : kEventSpecs.indices())
            if (kEventSpecs.at(row).type == type) return state.attaches.at(row);
        return EventAttach{};
    });
}

::fixy::Refined<::fixy::bounded_above<8>, std::size_t> PmuSample::attached_programs() const noexcept {
    return detail::attached_programs(state_);
}

::fixy::Refined<::fixy::bounded_above<8>, std::size_t> PmuSample::attach_failures() const noexcept {
    return detail::attach_failures(state_);
}

PmuSample::Snapshot PmuSample::snapshot() const noexcept { return Snapshot{.samples = timeline_write_index()}; }

}  // namespace crucible::perf
