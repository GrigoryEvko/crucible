// The compile-time checks of foundation/core/Backoff.h.

#include <foundation/core/Backoff.h>

#include <type_traits>

namespace foundation::core::detail::backoff_self_test {

using RetryBackoff = Backoff<unit::Millisecond, 100, 30000>;

// A backoff is a value of the size of its delay that copies, and no
// constructor takes a number.
static_assert(std::is_nothrow_copy_constructible_v<RetryBackoff> && std::is_nothrow_copy_assignable_v<RetryBackoff>);
static_assert(sizeof(RetryBackoff) == sizeof(RetryBackoff::Delay));
static_assert(!std::is_constructible_v<RetryBackoff, std::int64_t>);
static_assert(!std::is_constructible_v<RetryBackoff, RetryBackoff::Delay>);

// The first delay is Lo, each retry doubles it, and the double stops at Hi.
static_assert(RetryBackoff::first().count().raw() == 100);
static_assert(RetryBackoff::first().doubled().count().raw() == 200);
static_assert(RetryBackoff::first().doubled().doubled().doubled().count().raw() == 800);

[[nodiscard]] consteval std::int64_t delay_after(int retries) {
    RetryBackoff backoff = RetryBackoff::first();
    for (int retry = 0; retry < retries; ++retry)
        backoff = backoff.doubled();
    return backoff.count().raw();
}
static_assert(delay_after(8) == 25600);
static_assert(delay_after(9) == 30000);
static_assert(delay_after(40) == 30000);

// A range of one value stays at it.
static_assert(Backoff<unit::Second, 5, 5>::first().doubled() == Backoff<unit::Second, 5, 5>::first());

// The delay is a Quantity of the unit.
static_assert(std::is_same_v<decltype(RetryBackoff::first().delay()), Quantity<unit::Millisecond, std::uint64_t>>);
static_assert(RetryBackoff::first().delay() == Quantity<unit::Millisecond, std::uint64_t>{100});

// A range that starts at zero, or whose double could overflow, makes no
// backoff.
template <std::int64_t Lo, std::int64_t Hi>
concept MakesBackoff = requires { typename Backoff<unit::Millisecond, Lo, Hi>; }
                    && requires { Backoff<unit::Millisecond, Lo, Hi>::first(); };
static_assert(MakesBackoff<1, 1> && !MakesBackoff<0, 10> && !MakesBackoff<10, 5>);
static_assert(!MakesBackoff<1, INT64_MAX>);

}  // namespace foundation::core::detail::backoff_self_test
