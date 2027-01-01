// The compile-time checks of fixy/concurrent/StreamCount.h.

#include <fixy/concurrent/StreamCount.h>

#include <fixy/Mutation.h>

#include <cstdint>

namespace fixy::concurrent::detail::stream_count_checks {

// The end changes no count, and each ended word comes after each running one, also after one with
// a larger count.  The largest count of a ring stays below the end.
consteval bool keeps_the_count_and_the_end(std::uint64_t items) {
    auto const wide = ::fixy::mint_wide_monotonic<1024>(::fixy::WideStart::check_below_limit(items));
    StreamCount const running = StreamCount::running(wide);
    StreamCount const ended = StreamCount::ended(wide);
    return running.count() == items && !running.has_ended() && ended.count() == items && ended.has_ended()
        && running != ended && running < ended;
}
static_assert(keeps_the_count_and_the_end(0) && keeps_the_count_and_the_end(1));
static_assert(keeps_the_count_and_the_end(::fixy::wide_start_limit - 1));

consteval bool puts_each_end_last() {
    auto const none = ::fixy::mint_wide_monotonic<1>();
    auto const most =
        ::fixy::mint_wide_monotonic<1>(::fixy::WideStart::check_below_limit(::fixy::wide_start_limit - 1));
    return StreamCount::running(most) < StreamCount::ended(none) && StreamCount::running(none) == StreamCount{};
}
static_assert(puts_each_end_last());

static_assert(sizeof(StreamCount) == sizeof(std::uint64_t));

}  // namespace fixy::concurrent::detail::stream_count_checks
