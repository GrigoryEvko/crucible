// The compile-time checks of crucible/warden/DeadlineWatchdog.h.

#include <crucible/warden/DeadlineWatchdog.h>

namespace crucible::warden {

static_assert(sizeof(DeadlineWatchdog) <= 64, "DeadlineWatchdog must fit in one cache line");

namespace detail::deadline_watchdog_mint_check {
namespace fe = ::foundation::effects;
using ColdInit = fe::Ctx<fe::Init, fe::Row<fe::Effect::Init, fe::Effect::Alloc, fe::Effect::IO>>;
using InitLoad = ::fixy::InitLoadCtx;
using BgLoad = ::fixy::BgLoadCtx;
using TestRunner = ::fixy::TestRunnerCtx;
static_assert(CtxFitsDeadlineWatchdogMint<ColdInit> && CtxFitsDeadlineWatchdogMint<InitLoad>);
static_assert(!CtxFitsDeadlineWatchdogMint<BgLoad> && !CtxFitsDeadlineWatchdogMint<TestRunner>);
static_assert(!CtxFitsDeadlineWatchdogMint<fe::Ctx<>>);
// An observation reads a clock, so its context holds Nondet.  The cold
// init row and the drain row hold none.
static_assert(CtxFitsDeadlineWatchdog<BgLoad> && CtxFitsDeadlineWatchdog<InitLoad>
              && CtxFitsDeadlineWatchdog<TestRunner> && CtxFitsDeadlineWatchdog<::fixy::BgObserveCtx>);
static_assert(!CtxFitsDeadlineWatchdog<ColdInit> && !CtxFitsDeadlineWatchdog<::fixy::BgDrainCtx>);
static_assert(!CtxFitsDeadlineWatchdog<::fixy::HotFgCtx> && !CtxFitsDeadlineWatchdog<int>);
static_assert(!std::is_constructible_v<DeadlineWatchdog, WatchdogSource, const Policy&>,
              "The constructor is private.  A watchdog comes only from mint_deadline_watchdog.");
static_assert(sizeof(WatchdogSource) == sizeof(void*),
              "The source of a watchdog is the Box of its Senses alone: the empty Box is the empty Option.");
static_assert(!std::is_convertible_v<const ::crucible::perf::Senses*, WatchdogSource>,
              "A raw pointer is no source.  A source is a Box of a Senses that the watchdog owns, or it is none.");
static_assert(!std::is_copy_constructible_v<WatchdogSource>,
              "The watchdog owns its source, so a source does not copy.");
}  // namespace detail::deadline_watchdog_mint_check

namespace detail::deadline_watchdog_span_check {

constexpr uint64_t kSecond = 1000000000;
constexpr uint64_t kMinute = 60 * kSecond;
constexpr uint64_t kTenHours = 600 * kMinute;

// The verdict of a policy with ten misses in one minute.
consteval WatchdogVerdict judge(uint64_t misses, uint64_t elapsed_ns) {
    return judge_span(ObservedSpan{.misses = misses, .elapsed = BootReading::span_type{elapsed_ns}},
                      MissLimit{.budget = 10, .window = BootReading::span_type{kMinute}});
}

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

// A budget or a window of zero proves no verdict.
static_assert(judge_span(ObservedSpan{.misses = 5, .elapsed = BootReading::span_type{kMinute}},
                         MissLimit{.budget = 0, .window = BootReading::span_type{kMinute}})
              == WatchdogVerdict::InsufficientData);
static_assert(judge_span(ObservedSpan{.misses = 5, .elapsed = BootReading::span_type{kMinute}},
                         MissLimit{.budget = 1, .window = BootReading::span_type{0}})
              == WatchdogVerdict::InsufficientData);

// A product of the budget and the windows that does not fit in 64 bits proves
// no Downgrade.  A wrapped product would be 2^32, and it would prove one.
static_assert(judge_span(ObservedSpan{.misses = ~uint64_t{0},
                                      .elapsed = BootReading::span_type{(uint64_t{1} << 32) + 1}},
                         MissLimit{.budget = uint64_t{1} << 32, .window = BootReading::span_type{1}})
              == WatchdogVerdict::InsufficientData);

}  // namespace detail::deadline_watchdog_span_check

}  // namespace crucible::warden
