// The compile-time checks of crucible/warden/DeadlineWatchdog.h.

#include <crucible/warden/DeadlineWatchdog.h>

namespace crucible::warden {

// One background thread uses a watchdog, from a Box, so the two lines go to no other thread.
static_assert(sizeof(DeadlineWatchdog) <= 128, "DeadlineWatchdog must fit in two cache lines");

namespace detail::deadline_watchdog_mint_check {
namespace fe = ::foundation::effects;
using ColdInit = fe::Ctx<fe::Init, fe::Row<fe::Effect::Init, fe::Effect::Alloc, fe::Effect::IO>>;
using InitLoad = ::fixy::InitLoadCtx;
using BgLoad = ::fixy::BgLoadCtx;
using TestRunner = ::fixy::TestRunnerCtx;
static_assert(CtxFitsDeadlineWatchdogMint<ColdInit> && CtxFitsDeadlineWatchdogMint<InitLoad>);
static_assert(!CtxFitsDeadlineWatchdogMint<BgLoad> && !CtxFitsDeadlineWatchdogMint<TestRunner>);
static_assert(!CtxFitsDeadlineWatchdogMint<fe::Ctx<>>);
// An observation reads a clock and a file of the kernel, so its context holds
// Nondet, IO and Block.  The cold init row and the drain row hold no Nondet, and
// the observe row holds no IO.
static_assert(CtxFitsDeadlineWatchdog<BgLoad> && CtxFitsDeadlineWatchdog<InitLoad>
              && CtxFitsDeadlineWatchdog<TestRunner> && !CtxFitsDeadlineWatchdog<::fixy::BgObserveCtx>);
static_assert(!CtxFitsDeadlineWatchdog<ColdInit> && !CtxFitsDeadlineWatchdog<::fixy::BgDrainCtx>);
static_assert(!CtxFitsDeadlineWatchdog<::fixy::HotFgCtx> && !CtxFitsDeadlineWatchdog<int>);
static_assert(!std::is_constructible_v<DeadlineWatchdog, PreemptionCounter, const Policy&>,
              "The constructor is private.  A watchdog comes only from mint_deadline_watchdog.");
}  // namespace detail::deadline_watchdog_mint_check

namespace detail::deadline_watchdog_span_check {

constexpr uint64_t kSecond = 1000000000;
constexpr uint64_t kMinute = 60 * kSecond;
constexpr uint64_t kTenHours = 600 * kMinute;

// The verdict of a policy with ten misses in one minute, for two counts whose clocks give
// the inner and the outer span, and for two counts with no time beside their clocks.
consteval WatchdogVerdict judge(uint64_t misses, uint64_t inner_ns, uint64_t outer_ns) {
    return judge_span(ObservedSpan{.misses = misses,
                                   .inner = BootReading::span_type{inner_ns},
                                   .outer = BootReading::span_type{outer_ns}},
                      MissLimit{.budget = 10, .window = BootReading::span_type{kMinute}});
}
consteval WatchdogVerdict judge(uint64_t misses, uint64_t elapsed_ns) { return judge(misses, elapsed_ns, elapsed_ns); }

// A count of ten hours is no count of one minute.  Eleven preemptions in it can
// be one in an hour or all in one minute, so they prove nothing.
static_assert(judge(11, kTenHours) == WatchdogVerdict::InsufficientData);
static_assert(judge(6000, kTenHours) == WatchdogVerdict::InsufficientData);
static_assert(judge(10, kTenHours) == WatchdogVerdict::Healthy);
static_assert(judge(6001, kTenHours) == WatchdogVerdict::Downgrade);

// A span of exactly one window, and a span that is one nanosecond longer.
static_assert(judge(10, kMinute) == WatchdogVerdict::Healthy);
static_assert(judge(11, kMinute) == WatchdogVerdict::Downgrade);
static_assert(judge(20, kMinute + 1) == WatchdogVerdict::InsufficientData);
static_assert(judge(21, kMinute + 1) == WatchdogVerdict::Downgrade);

// A span that is shorter than a window proves only a Downgrade.
static_assert(judge(0, kSecond) == WatchdogVerdict::InsufficientData);
static_assert(judge(10, kMinute - 1) == WatchdogVerdict::InsufficientData);
static_assert(judge(11, kSecond) == WatchdogVerdict::Downgrade);
static_assert(judge(11, 0) == WatchdogVerdict::Downgrade);

// A stall beside a count makes only the outer span longer.  Twelve misses in one minute
// and a stall are no Downgrade, and a stall makes no Healthy of a span that is too short.
static_assert(judge(12, kMinute, kMinute) == WatchdogVerdict::Downgrade);
static_assert(judge(12, kMinute, kMinute + kSecond) == WatchdogVerdict::InsufficientData);
static_assert(judge(10, kMinute - 1, kTenHours) == WatchdogVerdict::InsufficientData);
static_assert(judge(10, kMinute, kTenHours) == WatchdogVerdict::Healthy);

// A budget or a window of zero proves no verdict.
constexpr ObservedSpan kOneMinute{
    .misses = 5, .inner = BootReading::span_type{kMinute}, .outer = BootReading::span_type{kMinute}};
static_assert(judge_span(kOneMinute, MissLimit{.budget = 0, .window = BootReading::span_type{kMinute}})
              == WatchdogVerdict::InsufficientData);
static_assert(judge_span(kOneMinute, MissLimit{.budget = 1, .window = BootReading::span_type{0}})
              == WatchdogVerdict::InsufficientData);

// A product of the budget and the windows that does not fit in 64 bits proves
// no Downgrade.  A wrapped product would be 2^32, and it would prove one.
static_assert(judge_span(ObservedSpan{.misses = ~uint64_t{0},
                                      .inner = BootReading::span_type{(uint64_t{1} << 32) + 1},
                                      .outer = BootReading::span_type{(uint64_t{1} << 32) + 1}},
                         MissLimit{.budget = uint64_t{1} << 32, .window = BootReading::span_type{1}})
              == WatchdogVerdict::InsufficientData);

}  // namespace detail::deadline_watchdog_span_check

// The verdict and its time are one word, so one atomic store publishes both.
static_assert(sizeof(TimedVerdict) == 8 && __is_trivially_copyable(TimedVerdict));
static_assert(TimedVerdict{}.verdict_when_observed() == WatchdogVerdict::NoData && !TimedVerdict{}.is_observed());

}  // namespace crucible::warden
