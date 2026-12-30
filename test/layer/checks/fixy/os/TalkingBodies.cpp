// The compile-time checks of fixy/os/TalkingBodies.h.

#include <fixy/os/TalkingBodies.h>

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace fixy::thread::talking_bodies_checks {

struct First {};
struct Second {};

template <class Channel>
struct End {
    using channel_type = Channel;
};

// Bodies that own the ends of the two channels, or none.
using WritesFirst = decltype([end = End<First>{}]() noexcept { static_cast<void>(end); });
using ReadsFirst = decltype([end = End<First>{}]() noexcept { static_cast<void>(end); });
using WritesSecond = decltype([end = End<Second>{}]() noexcept { static_cast<void>(end); });
using ReadsBoth = decltype([one = End<First>{}, two = End<Second>{}]() noexcept {
    static_cast<void>(one);
    static_cast<void>(two);
});
using Silent = decltype([count = std::uint32_t{0}]() noexcept { static_cast<void>(count); });

template <class... Bodies>
[[nodiscard]] consteval bool have_groups(::fixy::FixedArray<std::uint32_t, sizeof...(Bodies)> want) {
    auto const wanted = want.view();
    std::size_t position = 0;
    for (TalkGroup const group : talk_groups_v<Bodies...>) {
        if (wanted.get(position).match([group](auto value) noexcept { return *value != group.raw(); },
                                       []() noexcept { return true; }))
            return false;
        ++position;
    }
    return true;
}

// Two bodies talk through one channel type, and not through two.
static_assert(any_body_talks_v<WritesFirst, ReadsFirst>);
static_assert(!any_body_talks_v<WritesFirst, WritesSecond>);
static_assert(!any_body_talks_v<Silent, Silent>);
static_assert(!any_body_talks_v<WritesFirst>);

// A body between two channels joins the bodies of both into one group.  The group is the
// position of its first body.
static_assert(have_groups<WritesFirst, ReadsBoth, WritesSecond>({0, 0, 0}));
static_assert(have_groups<WritesFirst, WritesSecond, ReadsBoth>({0, 0, 0}));
static_assert(have_groups<Silent, WritesSecond, ReadsFirst, WritesSecond, WritesFirst>({0, 1, 2, 1, 2}));

// The end inside a wrapper counts.
using HoldsOption = decltype([end = ::fixy::some(End<First>{})]() noexcept { static_cast<void>(end); });
using HoldsRecord =
    decltype([ends = ::fixy::Record{std::uint32_t{0}, End<First>{}}]() noexcept { static_cast<void>(ends); });
static_assert(any_body_talks_v<HoldsOption, ReadsFirst>);
static_assert(any_body_talks_v<HoldsRecord, HoldsOption>);

// A borrow of an end is no end of the body.
End<First> shared_end{};
using BorrowsEnd = decltype([&end = shared_end]() noexcept { static_cast<void>(end); });
static_assert(!any_body_talks_v<BorrowsEnd, ReadsFirst>);

}  // namespace fixy::thread::talking_bodies_checks
