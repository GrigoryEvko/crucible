// The compile-time checks of foundation/os/WaitEngine.h.

#include <foundation/os/WaitEngine.h>

#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os::detail::wait_engine_checks {

// The back-off of a spin with no park: one turn at the first read, twice as
// many after each read that finds the predicate false, and at most
// kMostBackOffTurns, which the doubles reach and each later double keeps.
constexpr bool doubles_up_to_the_most() noexcept {
    BackOffTurns backoff = BackOffTurns::first();
    if (backoff.count().raw() != 1) return false;
    for (std::int64_t expected = 2; expected <= kMostBackOffTurns; expected *= 2) {
        backoff = backoff.doubled();
        if (backoff.count().raw() != expected) return false;
    }
    return backoff.doubled().count().raw() == kMostBackOffTurns;
}
static_assert(doubles_up_to_the_most());

// A predicate and a park give no exception, and the park gives a ParkOutcome.
// The call that can throw has no body, so the compiler cannot prove that it
// does not throw.
struct MayThrow final {
    bool operator()();
};
inline constexpr auto is_true = []() noexcept { return true; };
inline constexpr auto wakes = []() noexcept { return ParkOutcome::woke; };
static_assert(WaitPredicate<decltype(is_true)> && !WaitPredicate<MayThrow>);
static_assert(WaitPark<decltype(wakes)> && !WaitPark<decltype(is_true)>);

// No object of the engine or of its counter exists.
static_assert(!std::is_default_constructible_v<WaitEngine> && !std::is_default_constructible_v<EngineCounter>);

// The counts of the signs: a shard is one cache line of eight counts of 8
// bytes, so SpinSite holds at most eight kinds, and each kind is a cell of
// the shard.  The kinds of a dense enum hold the values 0 to N - 1, each one
// time, so a value past the count or a value of two kinds fails here.  A
// ninth kind fails here too, and does not spill into the line of the next
// shard.
static_assert(::foundation::reflect::DenseEnum<SpinSite>);
static_assert(::foundation::reflect::enum_count<SpinSite> == kSpinSiteCount);
static_assert(kSpinSiteCount <= 8 && kSpinSiteCount * sizeof(std::uint64_t) <= 64);

}  // namespace foundation::os::detail::wait_engine_checks
