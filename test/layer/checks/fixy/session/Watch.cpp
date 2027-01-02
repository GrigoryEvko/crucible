// The compile-time checks of fixy/session/Watch.h.

#include <fixy/session/Watch.h>

#include <fixy/Ctx.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>

namespace fixy::session::watch {

namespace detail {

static_assert(thread_capacity < (1u << stamp_index_bits),
              "the one-based slot index must fit the low bits of a holder stamp");

// The cell of the protocol text holds one word: the address of a text of
// static storage, which carries the count of its characters.  A record stays
// one cache line.
static_assert(sizeof(endpoint_record{}.protocol_text) == sizeof(std::uint64_t),
              "the cell of the protocol text holds the address of one text");
static_assert(sizeof(endpoint_record) == 64, "an endpoint record is one cache line");

}  // namespace detail

// Each declared read and write of a session opens a wait scope, also under
// check::Off.  The scope holds no wait-for chain, so it costs a few stores.
// The chain of its last trace lives in the suspect of its thread.
static_assert(sizeof(wait_scope) <= 10 * sizeof(std::uint64_t),
              "a wait scope holds no wait-for chain: the chain of its last trace lives in the suspect of its thread");
static_assert(sizeof(detail::wait_chain) > 10 * sizeof(std::uint64_t),
              "the bound above is meaningful only while a chain is larger than it");

// poll() keeps the rest of its pauses past a trace point, so the longest sleep and that
// rest fit the count.
static_assert(pauses_per_trace_point != 0
                  && ::foundation::os::Nap::longest().microseconds() * 1000 / ::foundation::os::kDozePauseNanos
                         < ~std::uint32_t{0} - pauses_per_trace_point,
              "the pauses of one sleep and of one trace point fit their count");
// The foreground thread, a drain and a start with no Div only spin in a wait of a session.
// A context with Div and no Alloc has no poll that sleeps, because its thread could not post
// its outbox.
namespace eff = ::foundation::effects;
using DivAlone = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Div>>;
static_assert(!eff::CtxMayDoze<::fixy::HotFgCtx> && !eff::CtxMayDoze<::fixy::BgDrainCtx>
                  && !eff::CtxMayDoze<::fixy::ColdInitCtx> && !eff::CtxMayDoze<DivAlone>,
              "a wait sleeps only in a context that owns Div and Alloc");
static_assert(eff::CtxMayDoze<::fixy::BgLoadCtx> && eff::CtxMayDoze<::fixy::TestRunnerCtx>);

// A wait traces first at suspect_after_trace_points, and then each
// confirm_after_trace_points.  A confirm of zero traces at each trace point.
static_assert(suspect_after_trace_points != 0 && confirm_after_trace_points != 0,
              "a wait traces only after it passed a trace point");

}  // namespace fixy::session::watch
