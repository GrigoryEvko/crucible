#pragma once

// The word that one side of a ring publishes: the count of its items, and whether that side
// ended.
//
// The end stands in the same word as the count.  So a side that reads the end of the other one
// reads its last count with it, and no second look is necessary.  With the end in a word of
// its own, a reader that looks one time can read the end and miss the last item.
//
// A count takes 63 bits and the end the last one.  The owner of the word keeps the count below
// the bit of the end: a WideMonotonic of fixy/Mutation.h starts below 2^62, and 2^62 items at
// 10^9 items in one second take 146 years.

#include <fixy/Mutation.h>

#include <compare>
#include <cstdint>

namespace fixy::concurrent {

// The count of the items of one side of a ring, and whether that side ended.  The order puts
// each ended word after each running one.
class StreamCount final {
    static constexpr std::uint64_t end_ = std::uint64_t{1} << 63;

    std::uint64_t word_ = 0;

    explicit constexpr StreamCount(std::uint64_t word) noexcept : word_{word} {}

public:
    // No item, and a side that goes on.
    constexpr StreamCount() noexcept = default;

    // The word of a side that goes on, and the word of a side that ended.
    template <std::uint64_t MaxStep>
    [[nodiscard]] static constexpr StreamCount running(::fixy::WideMonotonic<MaxStep> const& items) noexcept {
        return StreamCount{items.get()};
    }
    template <std::uint64_t MaxStep>
    [[nodiscard]] static constexpr StreamCount ended(::fixy::WideMonotonic<MaxStep> const& items) noexcept {
        return StreamCount{items.get() | end_};
    }

    [[nodiscard]] constexpr std::uint64_t count() const noexcept { return word_ & ~end_; }
    [[nodiscard]] constexpr bool has_ended() const noexcept { return (word_ & end_) != 0; }

    [[nodiscard]] friend constexpr bool operator==(StreamCount, StreamCount) noexcept = default;
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(StreamCount, StreamCount) noexcept = default;
};

}  // namespace fixy::concurrent
