// The compile-time checks of foundation/effects/WaitReach.h.

#include <foundation/effects/WaitReach.h>

#include <foundation/core/CallRef.h>
#include <foundation/core/Region.h>

#include <cstdint>
#include <utility>

namespace foundation::effects {

namespace detail::wait_reach_checks {

using Sleeps = Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::Block, Effect::Nondet>>;
using Spins = Ctx<Bg, Row<Effect::Bg, Effect::Div>>;
// A spin with a budget gives up, so its context owns Nondet and neither Block nor Div.
using SpinsForATime = Ctx<Bg, Row<Effect::Bg, Effect::Nondet>>;
using Allocates = Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO>>;

// Each way in which a body can keep a context.
template <class Context>
struct KeepsByReference final {
    Context const& ctx;
};
template <class Context>
struct KeepsAView final {
    ::foundation::core::View<Context const> contexts;
};
template <class Context>
struct KeepsAKeeper final {
    std::uint64_t count = 0;
    KeepsByReference<Context>& keeper;
};

template <class Context>
inline constexpr bool is_seen_in_each_way =
    !ReachesNoWaitContext<Context> && !ReachesNoWaitContext<Context const&>
    && !ReachesNoWaitContext<KeepsByReference<Context>> && !ReachesNoWaitContext<Context const*>
    && !ReachesNoWaitContext<KeepsAView<Context>> && !ReachesNoWaitContext<KeepsAKeeper<Context>>;
template <class Context>
inline constexpr bool is_legal_in_each_way =
    ReachesNoWaitContext<Context> && ReachesNoWaitContext<KeepsByReference<Context>>
    && ReachesNoWaitContext<Context const*> && ReachesNoWaitContext<KeepsAView<Context>>
    && ReachesNoWaitContext<KeepsAKeeper<Context>>;

static_assert(is_seen_in_each_way<Sleeps> && is_seen_in_each_way<Spins>);
static_assert(is_legal_in_each_way<SpinsForATime> && is_legal_in_each_way<Allocates>);

// A source by value builds a context of any row, so it is a hit too, and an erased object
// hides what it names.
struct KeepsSource final {
    Bg source;
};
struct KeepsErased final {
    ::foundation::core::ErasedAddress erased;
};
static_assert(!ReachesNoWaitContext<KeepsSource> && !ReachesNoWaitContext<KeepsErased>);

// A closure gives its captures.
inline constexpr auto closure_over = [](auto& kept) noexcept { return [&kept]() noexcept -> auto& { return kept; }; };
static_assert(!ReachesNoWaitContext<decltype(closure_over(std::declval<Sleeps&>()))>);
static_assert(ReachesNoWaitContext<decltype(closure_over(std::declval<std::uint64_t&>()))>);
static_assert(ReachesNoWaitContext<std::uint64_t> && ReachesNoWaitContext<void (*)(Sleeps const&)>);

}  // namespace detail::wait_reach_checks

}  // namespace foundation::effects
