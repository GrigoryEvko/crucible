#include <crucible/perf/SenseHub.h>

#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/HubPrograms.h>

#include <foundation/core/EnumFacts.h>
#include <foundation/os/File.h>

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
    // The form of the programs of object that count the system calls.
    SystemCallForm calls = SystemCallForm::tracepoints;
    // kNoBound for each group with a program that does not count, and zero for each other
    // one.
    SkippedRuns missing{};
};

SenseHub::SenseHub(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))} {}
SenseHub::SenseHub(SenseHub&&) noexcept = default;
SenseHub& SenseHub::operator=(SenseHub&&) noexcept = default;
SenseHub::~SenseHub() = default;

namespace {

using HubState = detail::FacadeDoor::State<SenseHub>;
using CounterIndex = ::fixy::Index<NUM_COUNTERS>;

// The fact of each slot, from the annotation of its enumerator.  A reserved slot has the
// fact of an estimate, which has no bound.
[[nodiscard]] consteval ::fixy::FixedArray<CounterFact, NUM_COUNTERS> read_counter_facts() {
    ::fixy::FixedArray<CounterFact, NUM_COUNTERS> facts{};
    for (CounterIndex const slot : facts.indices())
        facts.set(slot, ::foundation::core::enumerator_fact<Idx>(slot.raw(), CounterFact{}));
    return facts;
}
constexpr ::fixy::FixedArray<CounterFact, NUM_COUNTERS> kCounterFacts = read_counter_facts();

// The slot of the debt of the gauge at slot, or NUM_COUNTERS for a slot with no debt.
[[nodiscard]] constexpr std::size_t debt_slot_of(std::size_t slot) noexcept {
    if (slot <= std::size_t{NET_UNIX_ACTIVE}) return std::size_t{NET_TCP_ESTABLISHED_DEBT} + slot;
    return slot == std::size_t{FD_CURRENT} ? std::size_t{FD_CURRENT_DEBT} : std::size_t{NUM_COUNTERS};
}

// The value of a gauge with the plain sum sum and the debt debt.  A reader sees the sum
// before the debt of the same subtraction, so the value can stand below zero for a moment.
[[nodiscard]] uint64_t value_of_gauge(uint64_t sum, uint64_t debt) noexcept {
    uint64_t const value = ::fixy::wrapping_add(sum, debt);
    return ::fixy::bit_cast<std::int64_t>(value) < 0 ? 0 : value;
}

// The counters of a hub, or the zero snapshot for a hub with no mapping.
[[nodiscard]] Snapshot read_counters(HubState const& state) noexcept {
    Snapshot snapshot{};
    // The BPF producer bumps each counter with a full-barrier add, so an
    // acquire load here makes every kernel-side store that precedes a bump
    // visible, and stops the compiler hoisting later reads above it.
    // view_at of the mapping checks the bounds and the alignment, and it
    // starts the lifetime of the counters.  The mapping is shared, so the
    // view is a SharedView, and each read of a counter is an acquire load.
    state.counters.match(
        [&snapshot](detail::ReadOnlyMapping<SenseHubCountersTag> const& mapped) noexcept {
            for (::fixy::mmap::SharedView<uint64_t const, NUM_COUNTERS> const counters :
                 mapped.template view_at<uint64_t const, NUM_COUNTERS>(0)) {
                // The debts come first.  A debt that is newer than its sum would give a
                // gauge that is too high.
                for (CounterIndex const slot : counters.indices()) {
                    if (kCounterFacts.at(slot).kind == CounterKind::debt)
                        snapshot.counters.set(slot, counters.load_acquire(slot));
                }
                for (CounterIndex const slot : counters.indices()) {
                    if (kCounterFacts.at(slot).kind == CounterKind::debt) continue;
                    uint64_t const word = counters.load_acquire(slot);
                    snapshot.counters.set(slot,
                                          snapshot.counters.get(debt_slot_of(slot.raw()))
                                              .match([word](auto debt) noexcept { return value_of_gauge(word, *debt); },
                                                     [word]() noexcept { return word; }));
                }
            }
        },
        []() noexcept {});
    return snapshot;
}

// Adds count to the skipped runs of each group of program.
void add_skipped(SkippedRuns& skipped, detail::HubProgram const& program, uint64_t count) noexcept {
    for (::fixy::Index<kHubGroups> const group : skipped.indices()) {
        bool const is_of_program =
            group.raw() >= std::to_underlying(program.first) && group.raw() <= std::to_underlying(program.last);
        if (is_of_program) skipped.set(group, ::fixy::saturating_add(skipped.at(group), count));
    }
}

// The sum of the drops of group in snapshot.
[[nodiscard]] uint64_t sum_drops(Snapshot const& snapshot, HubGroup group) noexcept {
    uint64_t sum = 0;
    for (CounterIndex const slot : snapshot.counters.indices()) {
        CounterFact const fact = kCounterFacts.at(slot);
        if (fact.kind == CounterKind::drops && fact.group == group)
            sum = ::fixy::saturating_add(sum, snapshot.counters.at(slot));
    }
    return sum;
}

// True when the kernel runs the programs of many functions.  Root can turn all of them off
// with kernel.ftrace_enabled, and then they count nothing and report nothing.
[[nodiscard]] bool is_function_tracing_on(::foundation::effects::cap::IO io,
                                          ::foundation::effects::cap::Block block) noexcept {
    ::fixy::FixedText<16> text{};
    return ::foundation::os::read_file(io, block, "/proc/sys/kernel/ftrace_enabled", text).is_ok()
        && ::fixy::starts_with(text.view(), "1");
}

// The skipped runs of each group since the load.
[[nodiscard]] ::fixy::Result<SkippedRuns, ::foundation::os::Errno>
read_skipped(HubState const& state, HubWindowKey key, ::foundation::effects::cap::IO io,
             ::foundation::effects::cap::Block block) noexcept {
    SkippedRuns skipped = state.missing;
    CRUCIBLE_TRY(_,
                 state.object.visit_skipped_runs(key, [&skipped](::fixy::TextView name, std::uint64_t count) noexcept {
                     if (count != 0) add_skipped(skipped, detail::find_hub_program(name), count);
                 }));
    if (state.calls == SystemCallForm::many_functions && !is_function_tracing_on(io, block))
        add_skipped(skipped, detail::kSystemCallGroups, kNoBound);
    return skipped;
}

// True when the programs of state count a read of this thread.
[[nodiscard]] bool counts_a_read(HubState const& state, ::fixy::InitLoadCtx const& ctx) noexcept {
    uint64_t const before = read_counters(state)[IO_READ_OPS];
    // The read of the switch is the counted call.
    bool const is_on = is_function_tracing_on(ctx.cap().io, ctx.cap().block);
    return is_on && read_counters(state)[IO_READ_OPS] > before;
}

// Loads the object against the type records of kernel with the programs of the form
// calls, attaches its programs and maps the counters.  False means that the facade is
// unavailable in this form, and the reason is already reported.
[[nodiscard]] bool fill_state(HubState& state, ::fixy::InitLoadCtx const& ctx,
                              ::foundation::os::RootSetRef const& roots, detail::LoadFacts const& facts,
                              LoadReports reports, SystemCallForm calls) noexcept {
    const detail::LoadSpec spec{
        .facade = "BPF sense hub",
        .bytecode = detail::sense_hub_bpf_object(),
        .attach_advice = "no programs attached (apply CAP_BPF+CAP_PERFMON+CAP_DAC_READ_SEARCH; kernel missing "
                         "every tracepoint, or lacking CAP_PERFMON or CAP_DAC_READ_SEARCH)",
        .reports = reports,
        .calls = calls,
    };
    state.calls = calls;
    if (!state.object.load(ctx, roots, facts, spec)) return false;
    state.object.visit_missing_programs([&missing = state.missing](::fixy::TextView name) noexcept {
        add_skipped(missing, detail::find_hub_program(name), kNoBound);
    });
    state.counters = detail::map_array<SenseHubCountersTag>(ctx, state.object, spec, "counters",
                                                            ::fixy::ByteCount{NUM_COUNTERS * sizeof(uint64_t)});
    if (state.counters.is_none()) return false;
    if (calls == SystemCallForm::many_functions && !counts_a_read(state, ctx)) {
        detail::report_unavailable(reports, spec.facade, "the attach to many functions",
                                   "counts no call (kernel.ftrace_enabled is 0)");
        return false;
    }
    state.object.report_partial(spec.reports, spec.facade);
    return true;
}

}  // namespace

::fixy::Option<SenseHub> load_sense_hub(::fixy::InitLoadCtx const& ctx, ::foundation::os::RootSetRef const& roots,
                                        LoadOptions const& options) noexcept {
    return detail::with_load_facts(ctx, [&ctx, &roots, &options](detail::LoadFacts const& facts) noexcept {
        return detail::load_sense_hub_against(ctx, roots, facts, options);
    });
}

::fixy::Option<SenseHub> detail::load_sense_hub_against(::fixy::InitLoadCtx const& ctx,
                                                        ::foundation::os::RootSetRef const& roots,
                                                        LoadFacts const& facts, LoadOptions const& options) noexcept {
    auto const load_form = [&ctx, &roots, &facts](SystemCallForm calls, LoadReports reports) noexcept {
        return FacadeDoor::load<SenseHub>(
            ctx, [&ctx, &roots, &facts, calls, reports](FacadeDoor::State<SenseHub>& state) noexcept {
                return fill_state(state, ctx, roots, facts, reports, calls);
            });
    };
    if (options.system_calls == SystemCallForm::many_functions) {
        // Each kernel has the other form, so its load tells why the hub is unavailable.
        // This one is silent, unless the caller wants the lines of each step.
        ::fixy::Option<SenseHub> hub = load_form(
            SystemCallForm::many_functions, reports_each_step(options.reports) ? options.reports : LoadReports::none);
        if (hub.is_some()) return hub;
    }
    return load_form(SystemCallForm::tracepoints, options.reports);
}

Snapshot SenseHub::read(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
    return detail::read_held(state_, Snapshot{}, [](State const& state) noexcept { return read_counters(state); });
}

// The skipped runs come before the counters here and after them in end_window_.  So each
// run that the kernel skips between the two reads of the counters is one of the window.
::fixy::Result<HubWindowStart, ::foundation::os::Errno>
SenseHub::begin_window_(HubWindowKey key, ::foundation::effects::cap::IO io,
                        ::foundation::effects::cap::Block block) const noexcept {
    using Start = ::fixy::Result<HubWindowStart, ::foundation::os::Errno>;
    return detail::read_held(state_, Start{::fixy::err(::foundation::os::Errno::ebadf)},
                             [key, io, block](State const& state) noexcept -> Start {
                                 CRUCIBLE_TRY(skipped, read_skipped(state, key, io, block));
                                 return HubWindowStart{.counters = read_counters(state), .skipped = skipped};
                             });
}

::fixy::Result<HubWindow, ::foundation::os::Errno> SenseHub::end_window_(HubWindowKey key,
                                                                         ::foundation::effects::cap::IO io,
                                                                         ::foundation::effects::cap::Block block,
                                                                         HubWindowStart const& start) const noexcept {
    using Window = ::fixy::Result<HubWindow, ::foundation::os::Errno>;
    return detail::read_held(state_, Window{::fixy::err(::foundation::os::Errno::ebadf)},
                             [key, io, block, &start](State const& state) noexcept -> Window {
                                 HubWindow window{.end = read_counters(state)};
                                 window.growth = window.end - start.counters;
                                 CRUCIBLE_TRY(skipped, read_skipped(state, key, io, block));
                                 window.skipped_since_load = skipped;
                                 for (::fixy::Index<kHubGroups> const group : skipped.indices()) {
                                     uint64_t const now = skipped.at(group);
                                     uint64_t const before = start.skipped.at(group);
                                     bool const is_known = now != kNoBound && before != kNoBound;
                                     window.skipped.set(group,
                                                        is_known ? ::fixy::saturating_sub(now, before) : kNoBound);
                                 }
                                 return window;
                             });
}

CountRange HubWindow::range_of(Idx counter) const noexcept {
    CounterFact const fact =
        kCounterFacts.get(std::size_t{counter})
            .match([](auto found) noexcept { return CounterFact{*found}; }, []() noexcept { return CounterFact{}; });
    auto const count_skipped = [group = std::size_t{std::to_underlying(fact.group)}](SkippedRuns const& runs) noexcept {
        return runs.get(group).match([](auto found) noexcept { return uint64_t{*found}; },
                                     []() noexcept { return kNoBound; });
    };
    uint64_t const grown = growth[counter];
    switch (fact.kind) {
        case CounterKind::events:
            return CountRange{.low = grown, .high = ::fixy::saturating_add(grown, count_skipped(skipped))};
        case CounterKind::amount:
            return CountRange{.low = grown, .high = count_skipped(skipped) == 0 ? grown : kNoBound};
        case CounterKind::span: {
            bool const is_whole = count_skipped(skipped_since_load) == 0 && sum_drops(growth, fact.group) == 0;
            return is_whole ? CountRange{.low = grown, .high = grown} : CountRange{};
        }
        case CounterKind::gauge: {
            bool const is_whole = count_skipped(skipped_since_load) == 0 && sum_drops(end, fact.group) == 0;
            return is_whole ? CountRange{.low = end[counter], .high = end[counter]} : CountRange{};
        }
        case CounterKind::drops:
        case CounterKind::debt:
            return CountRange{.low = grown, .high = grown};
        case CounterKind::estimate:
        default:
            return CountRange{};
    }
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

::fixy::Option<SystemCallForm> SenseHub::system_call_form() const noexcept {
    return detail::read_held(state_, ::fixy::Option<SystemCallForm>{},
                             [](State const& state) noexcept { return ::fixy::some(state.calls); });
}

}  // namespace crucible::perf
