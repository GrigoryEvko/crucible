#pragma once

// What the grains of a loop of a pool give back: a value for each grain, or the error of
// the lowest grain that fails.
//
//   Cancelled              the error of a loop whose scope a thread cancelled
//   GrainFailure<E>        a failed grain and its error
//   GrainStop<E>           Cancelled, or the GrainFailure<E> of the lowest failed grain:
//                          the error of a loop whose body can fail
//   LowestFailure<E>       the lowest failed grain of a loop that runs
//   loop_result_t<Value, Given>
//                          the result of a loop that gives a Value, for a body that gives
//                          Given
//
// Error of a grain
//   A body of a grain gives nothing, a value, or a Result.  A member asks for a failure
//   before each grain, and it starts no grain above a failed one that it sees.  A member
//   that asked just before the error can still start one higher grain.  A lower grain
//   always runs, because only a failed grain stops others, and it stops only the higher
//   ones.  So no lower error stays unseen.  The loop then gives the lowest failed grain and
//   its error, and both are the same for each count of workers and each schedule, as long
//   as the body takes its result only from its grain.
//
//   The body reads no sign that a sibling failed.  Such a sign would let it wait for a
//   sibling, and a loop can run its grains one after another on one thread.  So a long
//   grain runs to its end, also when a lower grain failed before.
//
// Results after an error
//   Whether a grain above the failed one ran depends on the schedule.  So a loop that
//   fails gives no value of any grain, also not of the ones below the failed one: the
//   values exist only in the success of its Result.  map_grains ends each value that a
//   grain gave on the thread of its caller, before it returns.
//
//   Other effects of a higher grain stay.  Each grain runs to its end or does not start,
//   and the loop returns after the last one ended.  So the caller sees all effects of a
//   grain that ran, and none of a grain that did not start.  A grain that failed through a
//   loop of its own is no exception, but the grains of that inner loop above its failed one
//   ran or not, by the schedule.
//     - A body adds its progress to a ShardedTally of foundation/Sharded.h.  After an error
//       the count holds each grain up to the failed one, and the higher ones that ran.  The
//       count is thus at least the one of a loop on one thread, and it depends on the
//       schedule.
//     - A body cannot write an Atomic of its caller, because each loop refuses it (the
//       independent grains of fixy/concurrent/WorkerPool.h).  Only the doors for a test
//       admit such a body, and its writes stay in the same way.
//     - A write into a file, a socket or an object of static storage stays too, and no type
//       shows it.
//   So a caller of map_grains or reduce_grains starts again from the first grain after an
//   error.  A caller of for_each_grain can also go on from the failed grain, because each
//   grain below it ran.
//
// Cancel beside an error
//   Cancelled wins when the scope was cancelled before the loop ended.  A cancel stops low
//   grains too, so the lowest error that the loop saw can depend on the schedule then.

#include <fixy/os/ThreadTasks.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

// The error of a loop whose scope was cancelled (the scope of
// fixy/concurrent/WorkerPool.h).
enum class Cancelled : std::uint8_t {
    by_scope,
};

// An error of a grain: a value with no padding of 1, 2 or 4 bytes, such as an enum.  So one
// word holds the number of the grain and the error, and one atomic step keeps the lowest.
// The error crosses to the thread of the caller as the value of a grain does, so it passes
// the same test (JoinedValue of fixy/os/ThreadTasks.h): it can move to another thread, and
// it holds no borrow, also not by a number.
template <class Error>
concept GrainErrorValue =
    std::is_trivially_copyable_v<Error> && ::foundation::core::detail::has_no_padding_bit_at(^^Error)
    && (sizeof(Error) == 1 || sizeof(Error) == 2 || sizeof(Error) == 4) && ::fixy::thread::detail::JoinedValue<Error>;

// The count of grains that a loop whose body can fail has at most: the number of each one
// fits the upper half of the word of a GrainFailure, and the last number means no failure.
inline constexpr std::size_t kMostFailingGrains = 0xFFFFFFFF;

namespace detail::grain_results {

// The error in the lower half of a word whose maker put the bits of an Error there.
template <GrainErrorValue Error>
[[nodiscard]] constexpr Error error_of_word(std::uint64_t word) noexcept {
    using Bits = std::conditional_t<sizeof(Error) == 1, std::uint8_t,
                                    std::conditional_t<sizeof(Error) == 2, std::uint16_t, std::uint32_t>>;
    return __builtin_bit_cast(Error, ::foundation::core::wrapping_narrow<Bits>(word));
}

// The bits of an error as the lower half of a word.
template <GrainErrorValue Error>
[[nodiscard]] constexpr std::uint64_t word_of_error(Error error) noexcept {
    if constexpr (sizeof(Error) == 1) {
        return __builtin_bit_cast(std::uint8_t, error);
    } else if constexpr (sizeof(Error) == 2) {
        return __builtin_bit_cast(std::uint16_t, error);
    } else {
        return __builtin_bit_cast(std::uint32_t, error);
    }
}

}  // namespace detail::grain_results

// A failed grain of a loop and the error that its body gave.  One word holds the number of
// the grain in its upper half and the bits of the error in its lower half, so the least
// word is the one of the lowest grain.
template <GrainErrorValue Error>
class GrainFailure final {
public:
    // The grain is below kMostFailingGrains.
    constexpr GrainFailure(::foundation::core::GrainId grain, Error error) noexcept
        : word_{(std::uint64_t{grain.raw()} << 32) | detail::grain_results::word_of_error(error)} {
        CRUCIBLE_PRE(grain.raw() < kMostFailingGrains);
    }

    [[nodiscard]] constexpr ::foundation::core::GrainId grain() const noexcept {
        return ::foundation::core::GrainId{word_ >> 32};
    }
    [[nodiscard]] constexpr Error error() const noexcept { return detail::grain_results::error_of_word<Error>(word_); }

    // The word, whose order is the order of the grains.
    [[nodiscard]] constexpr std::uint64_t word() const noexcept { return word_; }

    [[nodiscard]] friend constexpr bool operator==(GrainFailure const&, GrainFailure const&) noexcept = default;

private:
    std::uint64_t word_ = 0;
};

// Why a loop whose body can fail gives no result.
template <GrainErrorValue Error>
using GrainStop = ::foundation::core::OneOf<Cancelled, GrainFailure<Error>>;

// The lowest failed grain of a loop that runs (the error of a grain).  Each member of the
// loop asks it before a grain and notes the error after one.
template <GrainErrorValue Error>
class LowestFailure final : ::foundation::Pinned<LowestFailure<Error>> {
public:
    constexpr LowestFailure() noexcept = default;

    // True for a grain above the lowest failed one, which must not start.
    [[nodiscard]] bool stops(::foundation::core::GrainId grain) const noexcept {
        return (word_.load_acquire() >> 32) < grain.raw();
    }

    // Keeps the failure when no lower grain failed before.
    void note(GrainFailure<Error> failure) noexcept { static_cast<void>(word_.fetch_min_acq_rel(failure.word())); }

    // The lowest failure, or no value when each grain that ran gave a success.  The caller
    // reads it after the last grain ended.
    [[nodiscard]] ::foundation::core::Option<GrainFailure<Error>> read() const noexcept {
        std::uint64_t const word = word_.load_acquire();
        if (word == kNoFailure) return ::foundation::core::none;
        return ::foundation::core::some(GrainFailure<Error>{::foundation::core::GrainId{word >> 32},
                                                            detail::grain_results::error_of_word<Error>(word)});
    }

private:
    static constexpr std::uint64_t kNoFailure = ~std::uint64_t{0};

    alignas(64)::foundation::core::Atomic<std::uint64_t> word_{kNoFailure};
};

namespace detail::grain_results {

// The value and the error of a body of a grain that gives Given.  The error of a loop
// whose body cannot fail is Cancelled.
template <class Given>
struct Parts final {
    using Value = Given;
    using Error = Cancelled;
};
template <>
struct Parts<void> final {
    using Value = ::foundation::core::Unit;
    using Error = Cancelled;
};
template <class Given>
    requires ::foundation::core::detail::IsResult<Given>
struct Parts<Given> final {
    using Value = ::foundation::core::detail::result_value_t<Given>;
    using Error = ::foundation::core::detail::result_error_t<Given>;
};

// The result of a loop that gives a Value, for a body of a grain that gives Given.
template <class Value, class Given>
struct LoopResult final {
    using type = ::foundation::core::Result<Value, Cancelled>;
};
template <class Value, class Given>
    requires ::foundation::core::detail::IsResult<Given>
struct LoopResult<Value, Given> final {
    using type = ::foundation::core::Result<Value, GrainStop<::foundation::core::detail::result_error_t<Given>>>;
};

}  // namespace detail::grain_results

// The value of a grain whose body gives Given: the value of a Result, Unit for a body that
// gives nothing, and else Given itself.
template <class Given>
using grain_value_t = typename detail::grain_results::Parts<std::remove_cvref_t<Given>>::Value;

// A body of a grain whose result can be an error.
template <class Given>
concept GivesGrainError = ::foundation::core::detail::IsResult<std::remove_cvref_t<Given>>;

// The error of a body of a grain that gives Given, a Result.
template <GivesGrainError Given>
using grain_error_t = typename detail::grain_results::Parts<std::remove_cvref_t<Given>>::Error;

// The result of a loop that gives a Value when each grain ended well, for a body of a grain
// that gives Given: the error is Cancelled, or a GrainStop when the body can fail.
template <class Value, class Given>
using loop_result_t = typename detail::grain_results::LoopResult<Value, std::remove_cvref_t<Given>>::type;

// What a body of a grain may give: no Result, or a Result whose error fits a LowestFailure.
// The question has no "or", so the compiler names GrainErrorValue when it refuses an error.
template <class Given>
concept GrainGiven = GrainErrorValue<typename detail::grain_results::Parts<std::remove_cvref_t<Given>>::Error>;

}  // namespace fixy::concurrent
