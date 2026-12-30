#pragma once

// The state of the sense hub and the two steps of its load.  Only the two source files of the
// hub include this header:
//   src/perf/SenseHub.cpp        the load on the caller, the counters and the windows
//   src/perf/SenseHubStart.cpp   the start and the end on a thread
//
// Steps of a load
//   load_hub_programs     the maps and the programs of the first form that the kernel takes.
//                         No program runs after it
//   attach_hub_programs   the attach of each program, and the mapping of the counters.  It
//                         reads no facts of the load, so the thread of a start can do it
//   The second step is a template, because its context is the one of the thread that runs it.
//   Each source file compiles it for one context.

#include <crucible/perf/LoadOptions.h>
#include <crucible/perf/SenseHub.h>
#include <crucible/perf/detail/BpfHub.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Process.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf {

// The tag of the mapping of the counters, which no mapping of another facade has.
struct SenseHubCountersTag {};

struct SenseHub::State : ::foundation::NonMovable<SenseHub::State> {
    static constexpr int kMaxLinks = 64;

    detail::BpfObject<kMaxLinks> object{};
    ::fixy::Option<detail::ReadOnlyMapping<SenseHubCountersTag>> counters{};
    // The first rows of the counters, which the programs can write on this host.  A read sums
    // only them.
    std::size_t rows = kCpuRows;
    // The form of the programs of object that count the system calls.
    SystemCallForm calls = SystemCallForm::tracepoints;
    // kNoBound for each group with a program that does not count, and zero for each other
    // one.
    SkippedRuns missing{};
    // The calls of each group that can have begun before the load, at most.  They end in any
    // later window with no count, so the number never goes down.
    SkippedRuns open_calls{};
};

namespace detail {

using HubState = FacadeDoor::State<SenseHub>;

// The state of a hub, or no value.
using HeldHubState = ::fixy::Option<::fixy::Box<HubState>>;

// The name of the hub in each line of a load.
inline constexpr ::fixy::TextView kHubFacade = "BPF sense hub";

// The lines of one load on stderr: for a form that does not come up, and for a hub that comes
// up with less than all of its programs.
struct HubReports final {
    LoadReports refusal = LoadReports::none;
    LoadReports partial = LoadReports::none;
};

// The two threads of a load whose calls end before the first window: the one that attaches the
// programs, and the one that waits for the hub.  They are one thread in a load with no
// thread of its own.  The handle of a start stays on the thread that started it, so each call
// that this thread is in ends before its wait gives the hub.
struct LoadThreads final {
    ::fixy::process::ThreadId attaching{};
    ::fixy::process::ThreadId waiting{};
};

// The reports of a load in the form calls.  Each kernel has the tracepoints, so their load
// tells why the hub is unavailable.  The refusal of another form is silent, unless the
// caller wants the lines of each step, because the next form can still come up.  A hub that
// comes up with less than all of its programs tells it in each form.
[[nodiscard]] HubReports reports_of(LoadOptions const& options, SystemCallForm calls) noexcept;

// What the hub tells the loader for a load with the programs of the form calls.
[[nodiscard]] LoadSpec spec_of_hub(LoadReports reports, SystemCallForm calls) noexcept;

// The first step of a load, against the type records of the kernel: the state with the form of
// the options, or with the next form before it that the kernel takes.  No value means that the
// hub is unavailable, and the reason is already reported.
[[nodiscard]] HeldHubState load_hub_programs(::fixy::InitLoadCtx const& ctx, ::foundation::os::RootSetRef const& roots,
                                             LoadOptions const& options) noexcept;

// The end of the second step, after the attach and the mapping: the programs that the kernel
// lacks, and the calls in progress.  False means that no program of a traced or a probed
// function runs, and the reason is already reported.
[[nodiscard]] bool settle_attached_hub(HubState& state, HubReports reports, SkippedRunsKey key,
                                       ::foundation::effects::cap::IO io, ::foundation::effects::cap::Block block,
                                       ::foundation::effects::cap::Nondet nondet, LoadThreads own) noexcept;

// The second step of a load.  The thread waiting gets the hub.  False means that the hub is
// unavailable in the form of state, and the reason is already reported.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsFacadeLoad<Ctx> && CtxFitsMapArray<Ctx>
[[nodiscard]] bool attach_hub_programs(HubState& state, Ctx const& ctx, HubReports reports,
                                       ::fixy::process::ThreadId waiting) noexcept {
    namespace eff = ::foundation::effects;
    LoadSpec const spec = spec_of_hub(reports.refusal, state.calls);
    if (!state.object.attach(ctx, spec)) return false;
    state.counters = map_array<SenseHubCountersTag>(ctx, state.object, spec, "counters",
                                                    ::fixy::ByteCount{kMapWords * sizeof(uint64_t)});
    if (state.counters.is_none()) return false;
    return settle_attached_hub(state, reports, ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx),
                               eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                               eff::extract_bare_from_ctx<eff::Effect::Block>(ctx),
                               eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx),
                               LoadThreads{.attaching = ::fixy::process::current_thread(ctx), .waiting = waiting});
}

}  // namespace detail

}  // namespace crucible::perf
