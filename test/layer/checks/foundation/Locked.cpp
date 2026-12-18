// The compile-time checks of foundation/Locked.h.

#include <foundation/Locked.h>

#include <foundation/core/Region.h>

#include <cstdint>
#include <type_traits>

namespace foundation::detail::locked_checks {

namespace eff = ::foundation::effects;

// The spin of with takes a context that owns Div and owns neither IO nor
// Block.
using SpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Div>>;
using ForegroundCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>>;
using IoSpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Div>>;
using BlockSpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Block, eff::Effect::Div>>;
static_assert(SpinWaitCtx<SpinnerCtx> && !SpinWaitCtx<ForegroundCtx> && !SpinWaitCtx<int>);
static_assert(!SpinWaitCtx<IoSpinnerCtx> && !SpinWaitCtx<BlockSpinnerCtx>);

// A count of turns is a count of its own domain: it does not mix with a count
// of elements.
static_assert(sizeof(SpinTurns) == sizeof(std::uint32_t) && std::is_trivially_copyable_v<SpinTurns>);
static_assert(!std::is_convertible_v<core::ElementCount, SpinTurns>);

// A body takes T& with no throw, and its result leaves the lock: a value or
// void, and no borrow of the value.
struct Gives final {
    [[nodiscard]] std::uint32_t operator()(std::uint32_t& value) const noexcept { return value; }
};
struct GivesNothing final {
    void operator()(std::uint32_t& value) const noexcept { value = 0; }
};
struct GivesBorrow final {
    [[nodiscard]] std::uint32_t& operator()(std::uint32_t& value) const noexcept { return value; }
};
struct GivesView final {
    [[nodiscard]] core::View<std::uint32_t> operator()(std::uint32_t& /*value*/) const noexcept { return {}; }
};
struct MayThrow final {
    [[nodiscard]] std::uint32_t operator()(std::uint32_t& value) const { return value; }
};
static_assert(LockBody<Gives, std::uint32_t> && LockBody<GivesNothing, std::uint32_t>);
static_assert(!LockBody<GivesBorrow, std::uint32_t> && !LockBody<GivesView, std::uint32_t>);
static_assert(!LockBody<MayThrow, std::uint32_t>);

// The doors give the result of the body, in an Option for the two doors that
// can give up.  A body that gives void gives Unit.
using Held = Locked<std::uint32_t>;
static_assert(std::is_same_v<decltype(std::declval<Held&>().try_with(Gives{})), core::Option<std::uint32_t>>);
static_assert(std::is_same_v<decltype(std::declval<Held&>().with_turns(SpinTurns{1U}, GivesNothing{})),
                             core::Option<core::Unit>>);
static_assert(
    std::is_same_v<decltype(std::declval<Held&>().with(std::declval<SpinnerCtx const&>(), Gives{})), std::uint32_t>);

template <class Lock, class CtxT>
concept spins_with = requires(Lock& lock, CtxT const& ctx) { lock.with(ctx, Gives{}); };
static_assert(spins_with<Held, SpinnerCtx> && !spins_with<Held, ForegroundCtx> && !spins_with<Held, IoSpinnerCtx>);

// A const Locked lends nothing.
template <class Lock>
concept tries = requires(Lock& lock) { lock.try_with(Gives{}); };
static_assert(tries<Held> && !tries<Held const>);

// The fork doors take the key, and the hold takes a context that may spin.
// A hold or a give with no key does not compile.
template <class Key>
concept gives_with = requires(Held& lock, Key key) { lock.give_after_fork(key); };
template <class CtxT, class Key>
concept holds_with = requires(Held& lock, CtxT const& ctx, Key key) { lock.hold_for_fork(ctx, key); };
template <class Lock>
concept gives_with_no_key = requires(Lock& lock) { lock.give_after_fork(); };
template <class Lock, class CtxT>
concept holds_with_no_key = requires(Lock& lock, CtxT const& ctx) { lock.hold_for_fork(ctx); };
static_assert(gives_with<detail::LockedForkKey> && !gives_with<int> && !gives_with_no_key<Held>);
static_assert(holds_with<SpinnerCtx, detail::LockedForkKey> && !holds_with<ForegroundCtx, detail::LockedForkKey>);
static_assert(!holds_with<SpinnerCtx, int> && !holds_with_no_key<Held, SpinnerCtx>);

// The back-off of a spin with no bound: one pause at the first read, twice as
// many after each held read, and at most kMostSpinPauses, which the doubles
// reach and each later double keeps.
constexpr bool doubles_up_to_the_most() noexcept {
    SpinBackoff backoff = SpinBackoff::first();
    if (backoff.count().raw() != 1) return false;
    for (std::int64_t expected = 2; expected <= kMostSpinPauses; expected *= 2) {
        backoff = backoff.doubled();
        if (backoff.count().raw() != expected) return false;
    }
    return backoff.doubled().count().raw() == kMostSpinPauses;
}
static_assert(doubles_up_to_the_most());

// The claim and the value take one cache line each, and the lock neither
// copies nor moves.
static_assert(sizeof(Held) == 128 && alignof(Held) == 64);
static_assert(!std::is_copy_constructible_v<Held> && !std::is_move_constructible_v<Held>);
static_assert(!std::is_copy_assignable_v<Held> && !std::is_move_assignable_v<Held>);

}  // namespace foundation::detail::locked_checks
