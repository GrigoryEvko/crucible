// The purger of the host source of the allocator (fixy/os/ChunkPurger.h).
//
//   - One purger lives at a time: a second mint gives no value, and the end
//     of the first frees the claim for the next mint.
//   - The first purge starts the period and purges nothing.  With a decay of
//     zero, each later purge purges and starts the next period.
//   - With a decay of one hour, a later reading purges nothing.
//   - A reading before the start of the period purges nothing, and the
//     period keeps its start.
//   - A trim purges both generations with no reading, and keeps the period.
//
// The readings come from a reader of CLOCK_MONOTONIC.  Each check reads
// only whether a purge ran, so no check waits for the clock.

#include <fixy/os/ChunkPurger.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Time.h>
#include <foundation/alloc/Purge.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr os::Nanoseconds kNoDecay{std::uint64_t{0}};
constexpr os::Nanoseconds kHourDecay{std::uint64_t{3600000000000}};

// A reading of CLOCK_MONOTONIC of the reader.
template <class Reader>
[[nodiscard]] pages::MonotonicReading read_now(TestRunnerCtx const& test, Reader const& reader) noexcept {
    return reader.read(eff::extract_bare_from_ctx<eff::Effect::Nondet>(test))
        .expect("the kernel gives a reading of CLOCK_MONOTONIC");
}

// The purger of the test, or the end of the test.
[[nodiscard]] ::fixy::Box<pages::HostChunkPurger> mint_or_end(TestRunnerCtx const& test,
                                                              os::Nanoseconds decay) noexcept {
    return pages::mint_host_chunk_purger(test, decay).expect("no other purger of the host lives in the test");
}

void one_purger_lives_at_a_time(TestRunnerCtx const& test) {
    {
        ::fixy::Box<pages::HostChunkPurger> const first = mint_or_end(test, pages::kHostChunkDecay);
        CRUCIBLE_TEST_ASSERT(test, first->decay() == pages::kHostChunkDecay);
        CRUCIBLE_TEST_ASSERT(test, pages::mint_host_chunk_purger(test, kNoDecay).is_none());
    }
    ::fixy::Box<pages::HostChunkPurger> const next = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, next->decay() == kNoDecay);
    pass(test, "  one_purger_lives_at_a_time: PASSED\n");
}

void first_purge_starts_the_period(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
    pass(test, "  first_purge_starts_the_period: PASSED\n");
}

void long_decay_waits(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kHourDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    pass(test, "  long_decay_waits: PASSED\n");
}

void kept_reading_purges_nothing(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    pages::MonotonicReading const kept = read_now(test, reader);
    pages::MonotonicReading const start = read_now(test, reader);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kNoDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, start).is_none());
    // The clock never steps back, so the kept reading is the start or an
    // earlier one, and only a reading equal to the start purges.
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, kept).is_some() == (kept == start));
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_some());
    pass(test, "  kept_reading_purges_nothing: PASSED\n");
}

void trim_keeps_the_period(TestRunnerCtx const& test) {
    auto const reader = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(test);
    ::fixy::Box<pages::HostChunkPurger> purger = mint_or_end(test, kHourDecay);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    ::foundation::alloc::PurgeCensus const trimmed = purger->trim(test);
    CRUCIBLE_TEST_ASSERT(test, trimmed.refused_runs.raw() == 0);
    CRUCIBLE_TEST_ASSERT(test, purger->purge(test, read_now(test, reader)).is_none());
    pass(test, "  trim_keeps_the_period: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    one_purger_lives_at_a_time(test);
    first_purge_starts_the_period(test);
    long_decay_waits(test);
    kept_reading_purges_nothing(test);
    trim_keeps_the_period(test);
    pass(test, "test_os_chunk_purger: PASSED\n");
    return 0;
}
