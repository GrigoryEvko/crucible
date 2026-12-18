#pragma once

// The delay of a retry: a delay that doubles after each refusal, up to a
// bound, and goes back to its first value after a success.
//
//   Backoff<Unit, Lo, Hi>       a delay of Lo to Hi units, such as the
//                               milliseconds of the next try of a booking
//   Backoff<...>::first()       the backoff at Lo
//   backoff.delay()             the delay, a Quantity of the unit
//   backoff.doubled()           the backoff of the next retry: twice the
//                               delay, and Hi when twice the delay passes Hi
//
// The delay is a Ranged<Lo, Hi> (foundation/core/Index.h), so no value of a
// backoff lies outside [Lo, Hi], and the double of a delay cannot overflow:
// the bound Hi is at most half of the largest std::int64_t.  A backoff is a
// value of the size of its delay, and it lives in the state of its one
// retrier, such as the thread of a broker.  It reads no clock: the caller
// waits for the delay, such as through a park word with a deadline.

#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>

#include <cstdint>

namespace foundation::core {

template <QuantityUnit Unit, std::int64_t Lo, std::int64_t Hi>
    requires(0 < Lo && Lo <= Hi && Hi <= INT64_MAX / 2)
class Backoff final {
public:
    // The count of units of a delay.
    using Delay = Ranged<Lo, Hi>;

    // The backoff of the first try, at Lo.
    [[nodiscard]] static constexpr Backoff first() noexcept { return Backoff{Delay::template constant<Lo>()}; }

    // The count of units of the delay.
    [[nodiscard]] constexpr Delay count() const noexcept { return delay_; }

    // The delay, as a Quantity of the unit.
    [[nodiscard]] constexpr Quantity<Unit, std::uint64_t> delay() const noexcept {
        return Quantity<Unit, std::uint64_t>{widen<std::uint64_t>(delay_.raw())};
    }

    // The backoff of the next retry: twice the delay, and Hi when twice the
    // delay passes Hi.  Twice a delay is at least 2 * Lo, so the double
    // never falls below Lo.
    [[nodiscard]] constexpr Backoff doubled() const noexcept {
        auto const twice = delay_ * Ranged<2, 2>::template constant<2>();
        return Backoff{Delay::check(twice.raw()).value_or(Delay::template constant<Hi>())};
    }

    [[nodiscard]] friend constexpr bool operator==(Backoff left, Backoff right) noexcept {
        return left.delay_ == right.delay_;
    }

private:
    explicit constexpr Backoff(Delay delay) noexcept : delay_{delay} {}

    Delay delay_ = Delay::template constant<Lo>();
};

}  // namespace foundation::core
