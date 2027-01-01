// The compile-time checks of crucible/LogRest.h.  The rest of the metadata log begins here at times
// that no clock gave.

#include <crucible/LogRest.h>

#include <cstdint>

namespace crucible::detail {

namespace {

using ::foundation::os::Nanoseconds;

constexpr uint64_t kDelay = kLogRestDelay.raw();
constexpr uint64_t kDecay = ::fixy::pages::kHostChunkDecay.raw();

// A rest begins one time, at the first park a delay after the first park with no message.  The next
// one needs a message first.
[[nodiscard]] consteval bool begins_one_time_after_a_message() noexcept {
    LogRest log_rest{};
    uint64_t now = 7;
    for (uint64_t round = 0; round < 3; ++round) {
        uint64_t const first = now;
        if (log_rest.begins(Nanoseconds{first})) return false;
        if (log_rest.begins(Nanoseconds{first + kDelay - 1})) return false;
        now = first + kDelay;
        if (!log_rest.begins(Nanoseconds{now})) return false;
        for (uint64_t turn = 0; turn < 5; ++turn) {
            now += kDecay;
            if (log_rest.begins(Nanoseconds{now})) return false;
        }
        log_rest.note_message();
    }
    return true;
}
static_assert(begins_one_time_after_a_message());

// A program whose messages come more often than the delay never gets a rest.
[[nodiscard]] consteval bool waits_for_the_whole_delay_after_each_message() noexcept {
    LogRest log_rest{};
    for (uint64_t turn = 0; turn < 20; ++turn) {
        uint64_t const first = turn * kDelay;
        if (log_rest.begins(Nanoseconds{first}) || log_rest.begins(Nanoseconds{first + kDelay - 1})) return false;
        log_rest.note_message();
    }
    return true;
}
static_assert(waits_for_the_whole_delay_after_each_message());

// A time before the first quiet park starts the delay again.
[[nodiscard]] consteval bool starts_again_at_an_earlier_time() noexcept {
    LogRest log_rest{};
    if (log_rest.begins(Nanoseconds{10 * kDelay}) || log_rest.begins(Nanoseconds{kDelay})) return false;
    return !log_rest.begins(Nanoseconds{2 * kDelay - 1}) && log_rest.begins(Nanoseconds{2 * kDelay});
}
static_assert(starts_again_at_an_earlier_time());

}  // namespace

}  // namespace crucible::detail
