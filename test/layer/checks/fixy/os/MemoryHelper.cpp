// The compile-time checks of fixy/os/MemoryHelper.h.

#include <fixy/os/MemoryHelper.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace fixy::pages {

// A helper that ends at the limit of its start would start again at the next take.
static_assert(kHelperEndBytes < kHelperStartBytes, "a helper ends at fewer held bytes than the ones that start it");
static_assert(kHelperEndBytes.raw() != 0, "a helper ends only below its limit, so with a limit of zero it never ends");

// The helper touches at most 24 KiB of its stack in a release build.  Large libraries, such as OpenBLAS and cuBLAS,
// have about 350 KiB of static thread storage together, and that storage stands in the same stack.
static_assert(kHelperStackBytes.raw() >= 2 * (std::size_t{24} << 10) + (std::size_t{512} << 10),
              "the stack of the helper must hold twice its depth and the static thread storage of the program");
static_assert(kHelperStackBytes < ::foundation::core::kHugePageBytes, "no huge page may back the stack of the helper");

namespace detail {

namespace {

// A level of a cgroup in MiB.  Each hit gives the MiB of offered pages that the kernel has to find.
class PlantedLevel final {
public:
    [[nodiscard]] consteval std::uint64_t reserve_at(std::size_t cache, std::size_t offered) noexcept {
        return meter_.note_hit({.cache = ::foundation::core::ByteCount{cache << 20},
                                .offered = ::foundation::core::ByteCount{offered << 20}})
            >> 20;
    }
    consteval void end_sleep() noexcept { meter_.note_quiet_sleep(); }

    // The pause after a hit with so much file cache, in milliseconds of 2^20 ns.
    [[nodiscard]] consteval std::uint64_t pause_after(std::size_t cache) noexcept {
        static_cast<void>(reserve_at(cache, 0));
        std::uint64_t const pause = meter_.pause_left();
        meter_.pass(pause);
        return pause >> 20;
    }
    [[nodiscard]] consteval std::uint64_t pause_left() const noexcept { return meter_.pause_left(); }
    [[nodiscard]] consteval bool answers_first() const noexcept { return meter_.has_to_answer_first(); }

private:
    LimitMeter meter_{};
};

// A level with little file cache is short at each hit, and each hit wakes the helper.  The reserve grows when less than
// half of it was left, and a sleep with no hit starts again with the first one.
[[nodiscard]] consteval bool keeps_a_reserve() {
    PlantedLevel level{};
    bool is_right = level.reserve_at(63, 0) == 256 && level.reserve_at(0, 128) == 256;
    is_right = is_right && level.reserve_at(0, 127) == 512 && level.reserve_at(0, 256) == 512;
    is_right = is_right && level.reserve_at(0, 0) == 1024 && level.pause_left() == 0;
    level.end_sleep();
    return is_right && level.reserve_at(0, 0) == 256;
}
static_assert(keeps_a_reserve());

// A level with much file cache is not short.  Its pause is the time in which a fast thread takes half of the cache, and
// four times the last one while the cache stays, up to the longest one.
[[nodiscard]] consteval bool pauses_with_file_cache() {
    PlantedLevel level{};
    bool is_right = level.reserve_at(64, 0) == 0 && level.pause_left() == std::uint64_t{16} << 20;
    PlantedLevel busy{};
    is_right = is_right && busy.pause_after(4096) == 1024 && busy.pause_after(4096) == 4096;
    is_right = is_right && busy.pause_after(4096) == 16384 && busy.pause_after(3072) == 65536;
    for (int count = 0; count < 8; ++count)
        static_cast<void>(busy.pause_after(3072));
    is_right = is_right && busy.pause_after(3072) == LimitMeter::kLongestPause >> 20;
    // A program takes the cache, so the pause is short again, and then the level is short.
    is_right = is_right && busy.pause_after(2000) == 500 && busy.pause_after(1000) == 250;
    return is_right && busy.reserve_at(10, 0) == 256 && busy.pause_left() == 0;
}
static_assert(pauses_with_file_cache());

// The first hit gets an answer before the read, because the kernel can have no page to take.  Each later one is read
// first.  A sleep with no hit forgets the readings, but not a sleep that ends inside of a pause.
[[nodiscard]] consteval bool answers_in_time() {
    PlantedLevel scarce{};
    bool is_right = scarce.answers_first() && scarce.reserve_at(0, 0) == 256 && !scarce.answers_first();
    scarce.end_sleep();
    is_right = is_right && scarce.answers_first();
    PlantedLevel cached{};
    is_right = is_right && cached.reserve_at(4096, 0) == 0 && !cached.answers_first();
    cached.end_sleep();
    is_right = is_right && !cached.answers_first() && cached.pause_left() != 0;
    is_right = is_right && cached.pause_after(4096) == 4096;
    cached.end_sleep();
    return is_right && cached.answers_first() && cached.pause_after(4096) == 1024;
}
static_assert(answers_in_time());
static_assert(LimitMeter::kFirstAnswer < LimitMeter::kFirstReserve);

// The MiB that a level lacks of the ready pages, with so many MiB of file cache and of offered pages.
[[nodiscard]] consteval std::uint64_t missing_ready(std::size_t cache, std::size_t offered) {
    return LimitMeter::missing_ready({.cache = ::foundation::core::ByteCount{cache << 20},
                                      .offered = ::foundation::core::ByteCount{offered << 20}})
        >> 20;
}
// A level holds the ready pages before its first hit, and they are fewer than the reserve of a shortage.  One with much
// file cache needs none, because the kernel takes that cache first.
static_assert(missing_ready(0, 0) == 64 && missing_ready(63, 40) == 24 && missing_ready(64, 0) == 0);
static_assert(missing_ready(0, 64) == 0 && missing_ready(0, 300) == 0);
static_assert(LimitMeter::kFirstAnswer < LimitMeter::kReady && LimitMeter::kReady < LimitMeter::kFirstReserve);

// A program rests after three periods with no change.  A run of another thread, a hit and an offer start the count
// again.  Runs that are each too short for a change add up to one.
[[nodiscard]] consteval bool settles_with_the_program() {
    RestMeter rest{};
    std::uint64_t others = 5 * RestMeter::kLeastRun;
    auto const pass = [&rest, &others](std::uint32_t periods, std::uint64_t run) {
        for (std::uint32_t count = 0; count < periods; ++count) {
            others += run;
            rest.pass_period(::foundation::os::Nanoseconds{others});
        }
        return rest.has_settled();
    };
    bool is_right = !pass(1, 0) && !pass(2, 0) && pass(1, 0) && pass(9, 0);
    is_right = is_right && !pass(1, RestMeter::kLeastRun) && !pass(2, 0) && pass(1, 0);
    rest.note_change();
    is_right = is_right && !rest.has_settled() && !pass(2, 0) && pass(1, 0);
    return is_right && pass(3, RestMeter::kLeastRun / 4) && !pass(1, RestMeter::kLeastRun / 4);
}
static_assert(settles_with_the_program());
// A heap that looked in the last period with a run comes to rest before the count ends.
static_assert(RestMeter::kPeriodsToSettle > ::foundation::alloc::kFlipsToRest);

}  // namespace

}  // namespace detail

}  // namespace fixy::pages
