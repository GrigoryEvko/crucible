// The compile-time checks of fixy/os/StartReport.h: the list of its doors, which the mark of its borrow needs.

#include <fixy/os/StartReport.h>

#include <fixy/Ctx.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/Verbs.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <type_traits>

namespace fixy::thread::start_report_checks {

namespace core = ::foundation::core;

// The closed surface of a report.  No door of the list takes a borrow, so the only borrow in the report is the one of
// itself, and the mark keeps_own_borrows{} is right.
inline constexpr core::TextView report_names{"StartReport rearm keep_to_the_end tell_started tell_refused wait "
                                             "outcome"};
CRUCIBLE_CLOSED_SURFACE(report_names, StartReport);
static_assert(core::detail::type_parts_v<StartReport>.keeps_own_borrows);
static_assert(!std::is_copy_constructible_v<StartReport> && !std::is_move_constructible_v<StartReport>);

// A context with no Block cannot wait and cannot tell.
template <class Ctx>
concept CanTell = requires(StartReport& report, Ctx const& ctx) { report.tell_started(ctx); };
template <class Ctx>
concept CanWait = requires(StartReport& report, Ctx const& ctx) { static_cast<void>(report.wait(ctx)); };
static_assert(CanTell<BgLoadCtx> && CanWait<InitLoadCtx>);
static_assert(!CanTell<HotFgCtx> && !CanWait<HotFgCtx> && !CanWait<ColdInitCtx>);

// A context with Block and no Alloc can tell.  It cannot wait, because the wait posts the open envelopes of the heap.
namespace eff = ::foundation::effects;
using NoAllocCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
static_assert(CanTell<NoAllocCtx> && !CanWait<NoAllocCtx>);

}  // namespace fixy::thread::start_report_checks
