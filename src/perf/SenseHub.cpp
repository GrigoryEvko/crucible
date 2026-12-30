#include <crucible/perf/SenseHub.h>

#include <crucible/perf/ProcText.h>
#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/HubCalls.h>
#include <crucible/perf/detail/HubPrograms.h>

#include "SenseHubState.h"

#include <fixy/os/Process.h>
#include <foundation/core/EnumFacts.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::perf {

namespace {

using detail::HeldHubState;
using detail::HubReports;
using detail::HubState;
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

// Adds count to the skipped runs of each group of groups.
void add_skipped(SkippedRuns& skipped, detail::HubGroupRange groups, uint64_t count) noexcept {
    for (::fixy::Index<kHubGroups> const group : skipped.indices()) {
        bool const is_of_groups =
            group.raw() >= std::to_underlying(groups.first) && group.raw() <= std::to_underlying(groups.last);
        if (is_of_groups) skipped.set(group, ::fixy::saturating_add(skipped.at(group), count));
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
                     if (count != 0) add_skipped(skipped, groups_of(detail::find_hub_program(name)), count);
                 }));
    if (state.calls != SystemCallForm::tracepoints && !is_function_tracing_on(io, block))
        add_skipped(skipped, detail::kSystemCallGroups, kNoBound);
    return skipped;
}

// The runs of the programs for the file calls that the kernel skipped, or zero when it does
// not tell them.
[[nodiscard]] uint64_t count_skipped_file_runs(HubState const& state, HubWindowKey key) noexcept {
    uint64_t skipped = 0;
    bool const is_told = state.object
                             .visit_skipped_runs(key,
                                                 [&skipped](::fixy::TextView name, std::uint64_t count) noexcept {
                                                     if (detail::find_hub_program(name).first == HubGroup::file_io)
                                                         skipped = ::fixy::saturating_add(skipped, count);
                                                 })
                             .is_ok();
    return is_told ? skipped : 0;
}

// The line about a switch at 0, which each form of many functions needs at 1.
constexpr ::fixy::TextView kSwitchIsOff = "count no call, because kernel.ftrace_enabled is 0";

// Why the programs of many functions of state do not run at a read of this thread, or no
// value when they do.  The kernel skips the run of a program that is busy on its CPU, and a
// skipped run also proves that the kernel calls the programs.
[[nodiscard]] ::fixy::Option<::fixy::TextView> find_silence(HubState const& state, HubWindowKey key,
                                                            ::foundation::effects::cap::IO io,
                                                            ::foundation::effects::cap::Block block) noexcept {
    uint64_t const skipped = count_skipped_file_runs(state, key);
    uint64_t const counted = read_counters(state)[IO_READ_OPS];
    // The read of the switch is the counted call.
    if (!is_function_tracing_on(io, block)) return ::fixy::some(::fixy::TextView{kSwitchIsOff});
    if (read_counters(state)[IO_READ_OPS] > counted || count_skipped_file_runs(state, key) > skipped)
        return ::fixy::none;
    return ::fixy::some(::fixy::TextView{"count no read of the thread that loads"});
}

// The threads of this process, or kNoBound when the kernel does not tell them.
[[nodiscard]] uint64_t count_threads(::foundation::effects::cap::IO io,
                                     ::foundation::effects::cap::Block block) noexcept {
    ::fixy::FixedText<8192> status{};
    if (::foundation::os::read_file(io, block, "/proc/self/status", status).is_err()) return kNoBound;
    return proc_text::count_of_line(status.view(), "Threads:").value_or(kNoBound);
}

// The groups that the call of the thread at path, its file syscall in /proc, can still
// change (groups_of_open_call).  A thread that ended is in no call.  The kernel does not
// tell the call of a thread that runs, so the look asks again for a short time.  A thread
// that always ran then counts for each group.
[[nodiscard]] ::fixy::Option<detail::HubGroupRange> look_at_thread(::foundation::effects::cap::IO io,
                                                                   ::foundation::effects::cap::Block block,
                                                                   ::foundation::os::AbsoluteCText path) noexcept {
    using ::foundation::os::Errno;
    constexpr int kMostLooks = 32;
    ::fixy::FixedText<256> text{};
    for (int look = 0; look < kMostLooks; ++look) {
        text.clear();
        auto const read = ::foundation::os::read_file(io, block, path, text);
        if (read.is_err_and([](Errno error) { return error == Errno::enoent || error == Errno::esrch; }))
            return ::fixy::none;
        if (read.is_err() || !detail::tells_a_running_thread(text.view())) break;
    }
    return detail::groups_of_open_call(text.view());
}

// The calls of each group that began before the call of this function and are in progress, at
// most: one for each thread of the process other than the ones of the load that is in such a
// call, and one in each group for a thread that the kernel does not tell.
//
// The kernel lists the threads in the order of their starts, and an end of a thread can cut
// the list.  So the count of the threads comes first, and each thread that the list lacks
// counts for each group.  A kernel with no file syscall gives no upper end.
[[nodiscard]] SkippedRuns count_open_calls(::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block,
                                           ::foundation::effects::cap::Nondet nondet,
                                           detail::LoadThreads own) noexcept {
    uint64_t const threads = count_threads(io, block);
    SkippedRuns open{};
    uint64_t listed = 0;
    bool tells_calls = false;
    auto look = [&](::foundation::os::DirectoryEntry const& entry) noexcept {
        ::foundation::os::AbsolutePathText<64> path{"/proc/self/task/"};
        bool const is_built =
            path.append(entry.name().c_text()).is_ok() && path.append(::fixy::CText{"/syscall"}).is_ok();
        ::fixy::TextView digits = entry.name().view();
        if (!is_built) return ::foundation::os::Visit::proceed;
        ++listed;
        std::uint64_t const thread = proc_text::take_decimal(digits).value_or(0);
        if (thread == std::to_underlying(own.attaching)) {
            ::fixy::FixedText<256> text{};
            tells_calls = ::foundation::os::read_file(io, block, path.c_text(), text).is_ok();
            return ::foundation::os::Visit::proceed;
        }
        if (thread == std::to_underlying(own.waiting)) return ::foundation::os::Visit::proceed;
        for (detail::HubGroupRange const groups : look_at_thread(io, block, path.c_text()))
            add_skipped(open, groups, 1);
        return ::foundation::os::Visit::proceed;
    };
    bool const is_listed = ::foundation::os::for_each_entry(io, block, nondet, "/proc/self/task", look).is_ok();
    bool const is_known = is_listed && tells_calls && threads != kNoBound;
    add_skipped(open, detail::kSystemCallGroups, is_known ? ::fixy::saturating_sub(threads, listed) : kNoBound);
    return open;
}

// The programs of the form calls in state, against the type records of the kernel.  False
// means that the hub is unavailable in this form, and the reason is already reported.
[[nodiscard]] bool load_programs(HubState& state, ::fixy::InitLoadCtx const& ctx,
                                 ::foundation::os::RootSetRef const& roots, detail::LoadFacts const& facts,
                                 HubReports reports, SystemCallForm calls) noexcept {
    state.calls = calls;
    return state.object.open_and_load(ctx, roots, facts, detail::spec_of_hub(reports.refusal, calls));
}

// The first value that load_form(calls, reports) gives, for the form of the options and
// then for each form before it in the list of SystemCallForm.
template <class LoadForm>
[[nodiscard]] auto load_first_form(::fixy::InitLoadCtx const& ctx, LoadOptions const& options,
                                   LoadForm const& load_form) noexcept {
    for (SystemCallForm const form :
         ::fixy::FixedArray<SystemCallForm, 2>{SystemCallForm::probed_functions, SystemCallForm::traced_functions}) {
        if (form > options.system_calls) continue;
        // The end of a hub waits for the kernel, so a form that cannot count loads nothing.
        if (!is_function_tracing_on(ctx.cap().io, ctx.cap().block)) {
            detail::report_unavailable(detail::reports_of(options, form).refusal, detail::kHubFacade,
                                       detail::name_call_form(form), kSwitchIsOff);
            continue;
        }
        auto loaded = load_form(form, detail::reports_of(options, form));
        if (loaded.is_some()) return loaded;
    }
    return load_form(SystemCallForm::tracepoints, detail::reports_of(options, SystemCallForm::tracepoints));
}

}  // namespace

HubReports detail::reports_of(LoadOptions const& options, SystemCallForm calls) noexcept {
    bool const is_last = calls == SystemCallForm::tracepoints;
    bool const tells_a_refusal = is_last || reports_each_step(options.reports);
    return HubReports{.refusal = tells_a_refusal ? options.reports : LoadReports::none, .partial = options.reports};
}

detail::LoadSpec detail::spec_of_hub(LoadReports reports, SystemCallForm calls) noexcept {
    return LoadSpec{
        .facade = kHubFacade,
        .bytecode = sense_hub_bpf_object(),
        .attach_advice = "no programs attached (apply CAP_BPF+CAP_PERFMON+CAP_DAC_READ_SEARCH; kernel missing "
                         "every tracepoint, or lacking CAP_PERFMON or CAP_DAC_READ_SEARCH)",
        .reports = reports,
        .calls = calls,
    };
}

bool detail::settle_attached_hub(HubState& state, HubReports reports, HubWindowKey key,
                                 ::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block,
                                 ::foundation::effects::cap::Nondet nondet, LoadThreads own) noexcept {
    state.object.visit_missing_programs([&missing = state.missing](::fixy::TextView name) noexcept {
        add_skipped(missing, groups_of(find_hub_program(name)), kNoBound);
    });
    if (state.calls != SystemCallForm::tracepoints) {
        ::fixy::Option<::fixy::TextView> const silence = find_silence(state, key, io, block);
        for (::fixy::TextView const reason : silence)
            report_unavailable(reports.refusal, kHubFacade, name_call_form(state.calls), reason);
        if (silence.is_some()) return false;
        // Each program is attached, so a call that begins from now on has its count.
        state.open_calls = count_open_calls(io, block, nondet, own);
    }
    state.object.report_partial(reports.partial, kHubFacade);
    return true;
}

HeldHubState detail::load_hub_programs(::fixy::InitLoadCtx const& ctx, ::foundation::os::RootSetRef const& roots,
                                       LoadOptions const& options) noexcept {
    return with_load_facts(ctx, [&ctx, &roots, &options](LoadFacts const& facts) noexcept -> HeldHubState {
        return load_first_form(
            ctx, options, [&ctx, &roots, &facts](SystemCallForm calls, HubReports reports) noexcept -> HeldHubState {
                return FacadeDoor::fill(::fixy::mint_box<HubState>(ctx.cap().alloc),
                                        [&ctx, &roots, &facts, calls, reports](HubState& held) noexcept {
                                            return load_programs(held, ctx, roots, facts, reports, calls);
                                        });
            });
    });
}

::fixy::Option<SenseHub> load_sense_hub(::fixy::InitLoadCtx const& ctx, ::foundation::os::RootSetRef const& roots,
                                        LoadOptions const& options) noexcept {
    return detail::with_load_facts(ctx, [&ctx, &roots, &options](detail::LoadFacts const& facts) noexcept {
        return detail::load_sense_hub_against(ctx, roots, facts, options);
    });
}

::fixy::Option<SenseHub> detail::load_sense_hub_against(::fixy::InitLoadCtx const& ctx,
                                                        ::foundation::os::RootSetRef const& roots,
                                                        LoadFacts const& facts, LoadOptions const& options) noexcept {
    return load_first_form(ctx, options, [&ctx, &roots, &facts](SystemCallForm calls, HubReports reports) noexcept {
        return FacadeDoor::load<SenseHub>(
            ctx, [&ctx, &roots, &facts, calls, reports](FacadeDoor::State<SenseHub>& state) noexcept {
                return load_programs(state, ctx, roots, facts, reports, calls)
                    && attach_hub_programs(state, ctx, reports, ::fixy::process::current_thread(ctx));
            });
    });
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
                                 for (::fixy::Index<kHubGroups> const group : skipped.indices()) {
                                     uint64_t const now = skipped.at(group);
                                     uint64_t const before = start.skipped.at(group);
                                     bool const is_known = now != kNoBound && before != kNoBound;
                                     uint64_t const grown = is_known ? ::fixy::saturating_sub(now, before) : kNoBound;
                                     // A call from before the load can end in this window.
                                     uint64_t const open = state.open_calls.at(group);
                                     window.skipped.set(group, ::fixy::saturating_add(grown, open));
                                     window.skipped_since_load.set(group, ::fixy::saturating_add(now, open));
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
