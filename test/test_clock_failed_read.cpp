// A clock read that fails, or that gives a value that the stamp cannot
// hold, gives an error and no reading.  The transaction log reads no clock,
// so a clock that fails changes none of its stamps.  The watch of a session
// wait reads no clock either, so a clock that jumps or fails changes no point
// at which a wait traces.
//
// A working clock does not fail, so a case plants its own clock in place of
// the clock_gettime of the vDSO, through the test door of
// fixy/os/ClockPlant.h.  The readers and the sleeper read the clock through
// the door of fixy/os/MonotonicClock.h, and the door calls the planted clock.
// The planted clock fails with an error, or it gives a specified reading.
// Each case sets each value, so the test knows each result.
//
// The clock of the vDSO gives each read that it cannot do to the system call,
// and it gives the word of the kernel.  So the door gives the error of a
// failed read with no second read.  A process with no vDSO clock asks the
// kernel through the raw system call primitive, and a case plants no clock to
// do a test of that path.

#include <crucible/MerkleDag.h>
#include <crucible/Transaction.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ClockPlant.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Time.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Watch.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/Vdso.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>
#include <ctime>
#include <limits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

namespace eff = ::foundation::effects;

using foundation::os::Errno;
using foundation::os::KernelTimespec;
using foundation::os::VdsoClockFunction;

// What the planted clock does.
enum class ClockPlan : std::uint8_t {
    Fail,  // each read fails with the error failure
    Fixed,  // each read gives fixed_reading
};

struct PlannedClock {
    ClockPlan plan = ClockPlan::Fail;
    Errno failure = Errno::eio;
    KernelTimespec fixed_reading{};
};

// Only the thread of main() reads and writes this state.  vdso_clock is the
// clock of the vDSO of the process, which the first plant of main() gives.
PlannedClock g_planned_clock{};
::fixy::Option<VdsoClockFunction> g_vdso_clock{};

// The clock that a case plants, in the C ABI of the clock of the vDSO.
int read_planned_clock(std::int32_t /*clock*/, KernelTimespec* reading) noexcept {
    if (g_planned_clock.plan == ClockPlan::Fail) return -foundation::os::error_number(g_planned_clock.failure);
    *reading = g_planned_clock.fixed_reading;
    return 0;
}

// Plants FUNCTION.  The function that the door called before is a plant of
// this test, or the clock of the vDSO that g_vdso_clock keeps.
void plant(::fixy::Option<VdsoClockFunction> function) noexcept {
    ::fixy::Option<VdsoClockFunction> const before = ::fixy::time::plant_clock(kTest, function);
    static_cast<void>(before);
}

void use_the_kernel_clock() noexcept { plant(g_vdso_clock); }

// Each read asks the kernel through the system call, as in a process with no
// vDSO clock.
void use_no_vdso_clock() noexcept { plant(::fixy::none); }

void fail_each_read(Errno failure) noexcept {
    g_planned_clock = PlannedClock{ClockPlan::Fail, failure, KernelTimespec{}};
    plant(::fixy::some(&read_planned_clock));
}

void give_each_read(std::int64_t seconds, std::int64_t nanos) noexcept {
    g_planned_clock = PlannedClock{ClockPlan::Fixed, Errno::eio, KernelTimespec{seconds, nanos}};
    plant(::fixy::some(&read_planned_clock));
}

constexpr std::time_t max_seconds = std::numeric_limits<std::time_t>::max();

// A reading that each reader refuses: a second field of -1.
void refuse_each_read() noexcept { give_each_read(-1, 0); }

// The number of failed checks.  Each case does all of its checks, so one
// run shows each failure.
struct Tally {
    int failures = 0;

    void expect(bool is_held) noexcept {
        if (!is_held) ++failures;
    }
};

// Says whether a read gave the error `expected` and no reading.  It prints
// the case when the read did not.
template <typename Result>
[[nodiscard]] bool is_refused_with(Result const& result, Errno expected, ::fixy::TextView what) {
    return result.match(
        [what](auto const& reading) {
            ::fixy::report(::fixy::Sink::Err, "{}: the read gave the reading {}, and it must give an error\n", what,
                           static_cast<unsigned long long>(reading.peek()));
            return false;
        },
        [what, expected](Errno const& error) {
            if (error != expected) {
                ::fixy::report(::fixy::Sink::Err, "{}: the read gave the error number {}, and it must give {}\n", what,
                               foundation::os::error_number(error), foundation::os::error_number(expected));
                return false;
            }
            return true;
        });
}

// Says whether a read gave the reading `expected_nanos`.  It prints the case
// when the read did not.
template <typename Result>
[[nodiscard]] bool is_reading_of(Result const& result, std::uint64_t expected_nanos, ::fixy::TextView what) {
    return result.match(
        [what, expected_nanos](auto const& reading) {
            if (reading.peek() != expected_nanos) {
                ::fixy::report(::fixy::Sink::Err, "{}: the read gave the reading {}, and it must give {}\n", what,
                               static_cast<unsigned long long>(reading.peek()),
                               static_cast<unsigned long long>(expected_nanos));
                return false;
            }
            return true;
        },
        [what, expected_nanos](Errno const& error) {
            ::fixy::report(::fixy::Sink::Err,
                           "{}: the read gave the error number {}, and it must give the reading {}\n", what,
                           foundation::os::error_number(error), static_cast<unsigned long long>(expected_nanos));
            return false;
        });
}

// Says whether a read gave a reading above `floor_nanos`.
template <typename Result>
[[nodiscard]] bool is_reading_above(Result const& result, std::uint64_t floor_nanos) noexcept {
    return result.match([floor_nanos](auto const& reading) noexcept { return reading.peek() > floor_nanos; },
                        [](Errno const&) noexcept { return false; });
}

// An unclamped reader.  The reader refuses a negative field, a nanosecond
// field of a full second, and a count of more than 64 bits.  The first read
// gets a specified value, and the reader must give that value with no change.
// This shows that the reader reads the planted clock.  A failed read gives
// its error, and the reader gives that error.
void realtime_reader_refuses_what_it_cannot_stamp(Tally& tally) {
    const fixy::TestRunnerCtx ctx{eff::testing::test()};
    const auto realtime = fixy::time::mint_clock_reader<fixy::ClockSource_v::Realtime>(ctx);
    const eff::cap::Nondet nondet = ctx.cap().nondet;

    give_each_read(2, 5);
    const auto fixed = realtime.read(nondet);
    fail_each_read(Errno::einval);
    const auto failed = realtime.read(nondet);
    give_each_read(-5, 0);
    const auto before_epoch = realtime.read(nondet);
    give_each_read(0, -1);
    const auto negative_nanos = realtime.read(nondet);
    give_each_read(0, 1000000000);
    const auto full_second = realtime.read(nondet);
    give_each_read(max_seconds, 999999999);
    const auto past_64_bits = realtime.read(nondet);
    use_the_kernel_clock();

    tally.expect(is_reading_of(fixed, 2000000005, "Realtime, a reading of 2 s and 5 ns"));
    tally.expect(is_refused_with(failed, Errno::einval, "Realtime, a read that fails with EINVAL"));
    tally.expect(is_refused_with(before_epoch, Errno::erange, "Realtime, a second field of -5"));
    tally.expect(is_refused_with(negative_nanos, Errno::erange, "Realtime, a nanosecond field of -1"));
    tally.expect(is_refused_with(full_second, Errno::erange, "Realtime, a nanosecond field of one second"));
    tally.expect(is_refused_with(past_64_bits, Errno::eoverflow, "Realtime, a count past 64 bits"));
}

// A clamped reader.  A refused value after a good read gives an error, and
// not the floor that the good read set.  A refused value does not move the
// floor, so a subsequent good read gives its own value.
void monotonic_reader_gives_no_floor_for_a_failed_read(Tally& tally) {
    const fixy::TestRunnerCtx ctx{eff::testing::test()};
    const auto monotonic = fixy::time::mint_clock_reader<fixy::ClockSource_v::Monotonic>(ctx);
    const eff::cap::Nondet nondet = ctx.cap().nondet;

    give_each_read(100, 0);
    const auto first = monotonic.read(nondet);
    give_each_read(50, 0);
    const auto regressed = monotonic.read(nondet);
    give_each_read(-5, 0);
    const auto negative = monotonic.read(nondet);
    give_each_read(max_seconds, 999999999);
    const auto past_64_bits = monotonic.read(nondet);
    give_each_read(150, 0);
    const auto later = monotonic.read(nondet);
    use_the_kernel_clock();

    tally.expect(is_reading_of(first, 100000000000, "Monotonic, a reading of 100 s"));
    tally.expect(is_reading_of(regressed, 100000000000, "Monotonic, a reading of 50 s below a floor of 100 s"));
    tally.expect(is_refused_with(negative, Errno::erange, "Monotonic, a second field of -5 after a reading of 100 s"));
    tally.expect(is_refused_with(past_64_bits, Errno::eoverflow, "Monotonic, a count past 64 bits"));
    tally.expect(is_reading_of(later, 150000000000, "Monotonic, a reading of 150 s after two refused values"));
}

// The sleeper reads the monotonic clock for its deadline.  A deadline with a
// negative second field makes the kernel refuse clock_nanosleep with EINVAL,
// and the sleeper gives that error.  A reading with a nanosecond field of a
// full second gives EINVAL, the answer of the kernel for such a deadline.  A
// reading that gives no deadline in 64 bits gives EOVERFLOW.  A failed read
// gives its error, and the sleeper does not sleep.
void sleeper_gives_the_error_of_a_failed_call(Tally& tally) {
    const fixy::TestRunnerCtx ctx{eff::testing::test()};
    const auto sleeper = fixy::time::mint_bounded_sleep<1000>(ctx);

    give_each_read(-5, 0);
    const auto refused_deadline = sleeper.sleep_for(0);
    give_each_read(0, 1000000000);
    const auto full_second = sleeper.sleep_for(0);
    give_each_read(max_seconds, 999999999);
    const auto past_64_bits = sleeper.sleep_for(1000);
    fail_each_read(Errno::efault);
    const auto failed = sleeper.sleep_for(0);
    use_the_kernel_clock();
    const auto slept = sleeper.sleep_for(0);
    use_no_vdso_clock();
    const auto slept_by_the_system_call = sleeper.sleep_for(0);
    use_the_kernel_clock();

    tally.expect(refused_deadline.err().value_or(Errno::eio) == Errno::einval);
    tally.expect(full_second.err().value_or(Errno::eio) == Errno::einval);
    tally.expect(past_64_bits.err().value_or(Errno::eio) == Errno::eoverflow);
    tally.expect(failed.err().value_or(Errno::eio) == Errno::efault);
    tally.expect(slept.is_ok());
    tally.expect(slept_by_the_system_call.is_ok());
}

// A clock that the kernel does not have.  The clock of the vDSO gives the
// read to the system call, and the read gives the error of the kernel.  A
// process with no vDSO clock asks the kernel through the system call, and it
// gets the same error, and the reading of a clock that the kernel has.
void read_of_a_clock_the_kernel_refuses_gives_its_error(Tally& tally) {
    constexpr fixy::time::ClockId no_clock = static_cast<fixy::time::ClockId>(99);
    const fixy::TestRunnerCtx ctx{eff::testing::test()};
    const fixy::time::ClockReadKey key = fixy::mint_grant_key<fixy::atom::syscall::SyscallId::clock_gettime>(ctx);
    const auto monotonic = fixy::time::mint_clock_reader<fixy::ClockSource_v::Monotonic>(ctx);
    use_the_kernel_clock();
    const auto refused = fixy::time::detail::read_clock_nanos(key, no_clock);
    use_no_vdso_clock();
    const auto refused_by_the_system_call = fixy::time::detail::read_clock_nanos(key, no_clock);
    const auto read_by_the_system_call = monotonic.read(ctx.cap().nondet);
    use_the_kernel_clock();

    tally.expect(refused.err().value_or(Errno::eio) == Errno::einval);
    tally.expect(refused_by_the_system_call.err().value_or(Errno::eio) == Errno::einval);
    tally.expect(is_reading_above(read_by_the_system_call, 0));
}

// A plant gives the function that the door called before it.  A plant of no
// function makes the vDSO door give no value, so the readers ask the kernel.
void plant_gives_the_clock_before_it(Tally& tally) {
    fail_each_read(Errno::eio);
    const ::fixy::Option<VdsoClockFunction> planted = ::fixy::time::plant_clock(kTest, ::fixy::none);
    const bool has_no_vdso_read =
        ::foundation::os::read_vdso_clock(std::to_underlying(fixy::time::ClockId::monotonic)).is_none();
    const ::fixy::Option<VdsoClockFunction> unplanted = ::fixy::time::plant_clock(kTest, g_vdso_clock);

    tally.expect(planted == ::fixy::some(&read_planned_clock));
    tally.expect(has_no_vdso_read);
    tally.expect(unplanted.is_none());
}

// The time of a program that owns its clock.  Each read gives the next second.
std::int64_t g_owned_seconds = 40;
[[nodiscard]] KernelTimespec next_owned_time() noexcept { return KernelTimespec{++g_owned_seconds, 7}; }

// The door of a program that owns its time.  Each clock then gives the time of the
// program, and each read asks the program one time.
void owned_time_is_the_time_of_each_clock(Tally& tally) {
    const fixy::TestRunnerCtx ctx{eff::testing::test()};
    const auto monotonic = fixy::time::mint_clock_reader<fixy::ClockSource_v::Monotonic>(ctx);
    const auto realtime = fixy::time::mint_clock_reader<fixy::ClockSource_v::Realtime>(ctx);
    const eff::cap::Nondet nondet = ctx.cap().nondet;

    plant(::fixy::some(&::fixy::time::read_planted_clock<&next_owned_time>));
    const auto first = realtime.read(nondet);
    const auto second = realtime.read(nondet);
    g_owned_seconds = 199;
    const auto third = monotonic.read(nondet);
    use_the_kernel_clock();

    tally.expect(is_reading_of(first, 41000000007, "Realtime, the first time of the program"));
    tally.expect(is_reading_of(second, 42000000007, "Realtime, the second time of the program"));
    tally.expect(is_reading_of(third, 200000000007, "Monotonic, the time of the program at 200 s"));
}

// The owner proof of a log that this one thread operates.
class SoloOwner {
public:
    [[nodiscard]] static SoloOwner claim() noexcept { return SoloOwner{}; }
    SoloOwner(const SoloOwner&) = delete("the owner proof stays with its thread");
    SoloOwner(SoloOwner&&) = delete("the owner proof stays with its thread");
    SoloOwner& operator=(const SoloOwner&) = delete("the owner proof stays with its thread");
    SoloOwner& operator=(SoloOwner&&) = delete("the owner proof stays with its thread");
    ~SoloOwner() {}

private:
    SoloOwner() noexcept {}
};

// Says whether a transaction holds the place `expected` in the order of the
// events of its log.
[[nodiscard]] bool holds_place(::fixy::Option<std::uint64_t> place, std::uint64_t expected, ::fixy::TextView what) {
    return place.match(
        [expected, what](std::uint64_t held) {
            if (held == expected) return true;
            ::fixy::report(::fixy::Sink::Err, "{}: the transaction holds the place {}, and it must hold {}\n", what,
                           static_cast<unsigned long long>(held), static_cast<unsigned long long>(expected));
            return false;
        },
        [what]() {
            ::fixy::report(::fixy::Sink::Err, "{}: a later claim reused the slot of the transaction\n", what);
            return false;
        });
}

// The place of the last event of a transaction.
[[nodiscard]] std::uint64_t place_of(crucible::Transaction const& tx) noexcept { return tx.event_order.get(); }

// Makes a region of one operation of the schema and calculates its merkle
// root.  The operation and the region are in the arena.
[[nodiscard]] crucible::RegionNode*
committed_region(eff::Test const& test, ::fixy::BumpArena<crucible::DagArena>& arena, crucible::SchemaHash schema) {
    const crucible::DagRef<crucible::RegionNode> region =
        ::foundation::core::with_arena_frame(arena, [alloc = test.alloc, schema](auto& frame) noexcept {
            auto ops_run = crucible::make_op_run(alloc, frame, 1);
            crucible::hold_op(ops_run, 0)->schema_hash = schema;
            return crucible::make_region(alloc, frame, ops_run).weaken();
        });
    crucible::recompute_merkle(*region);
    return &*region;
}

// The log stamps the transaction at each change of state with the next place
// of its own count, and it reads no clock.  So a clock that refuses each read
// or gives a fixed reading changes no stamp.  The case does a test of each
// stamp site of the log: begin_tx, commit, activate (the displaced
// transaction and the new one) and rollback (the two again).
void transaction_stamps_read_no_clock(Tally& tally) {
    const auto test = eff::testing::test();
    const SoloOwner owner = SoloOwner::claim();
    // The log holds a key of the store that owns a region.  The test has no
    // store, so the key of a region is its content hash.
    struct TestRegions final {};
    using RegionKey = ::fixy::Id<TestRegions, std::uint64_t>;
    crucible::TransactionLog<16, SoloOwner, RegionKey> log{};
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(
        ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});

    crucible::RegionNode* regions[3] = {committed_region(test, arena, crucible::SchemaHash{0xFEED}),
                                        committed_region(test, arena, crucible::SchemaHash{0xBEEF}),
                                        committed_region(test, arena, crucible::SchemaHash{0xCAFE})};
    for (crucible::RegionNode const* region : regions) {
        if (region == nullptr || region->merkle_hash.raw() == 0) {
            ::fixy::report(::fixy::Sink::Err, "the test could not build a region with a merkle root\n");
            tally.expect(false);
            return;
        }
    }
    using Log = crucible::TransactionLog<16, SoloOwner, RegionKey>;
    const auto commit = [&log, &owner](Log::Draft&& draft, crucible::RegionNode* region) {
        return log
            .commit(owner, std::move(draft), RegionKey{region->content_hash.raw()}, region->content_hash,
                    region->merkle_hash)
            .expect("no claim runs between the claim and its commit");
    };
    const auto place = [&log, &owner](Log::Committed committed) {
        return log.with_tx(owner, committed, place_of).ok();
    };

    give_each_read(7, 0);
    auto first_draft = log.begin_tx(owner, ::fixy::session::StepId{1});
    tally.expect(holds_place(log.with_draft(owner, first_draft, place_of).ok(), 1,
                             "begin_tx of the first transaction, with the clock at 7 s"));

    refuse_each_read();
    const Log::Committed first = commit(std::move(first_draft), regions[0]);
    tally.expect(holds_place(place(first), 2, "commit of the first transaction, with a clock that fails"));

    give_each_read(8, 0);
    tally.expect(log.activate(owner, first).expect("fresh").is_none());
    tally.expect(holds_place(place(first), 3, "activate of the first transaction, with the clock at 8 s"));

    refuse_each_read();
    auto second_draft = log.begin_tx(owner, ::fixy::session::StepId{2});
    tally.expect(holds_place(log.with_draft(owner, second_draft, place_of).ok(), 4,
                             "begin_tx of the second transaction, with a clock that fails"));

    give_each_read(9, 0);
    const Log::Committed second = commit(std::move(second_draft), regions[1]);
    tally.expect(holds_place(place(second), 5, "commit of the second transaction, with the clock at 9 s"));

    refuse_each_read();
    tally.expect(log.activate(owner, second).expect("fresh") == ::fixy::some(first));
    tally.expect(holds_place(place(first), 6, "the first transaction, displaced with a clock that fails"));
    tally.expect(holds_place(place(second), 7, "activate of the second transaction, with a clock that fails"));

    give_each_read(10, 0);
    auto third_draft = log.begin_tx(owner, ::fixy::session::StepId{3});
    give_each_read(11, 0);
    const Log::Committed third = commit(std::move(third_draft), regions[2]);
    give_each_read(12, 0);
    tally.expect(log.activate(owner, third).expect("fresh") == ::fixy::some(second));
    tally.expect(holds_place(place(second), 10, "the second transaction, displaced with the clock at 12 s"));
    tally.expect(holds_place(place(third), 11, "activate of the third transaction, with the clock at 12 s"));

    refuse_each_read();
    tally.expect(log.rollback(owner));
    tally.expect(holds_place(place(third), 12, "the third transaction, rolled back with a clock that fails"));
    tally.expect(holds_place(place(second), 13, "the second transaction, restored with a clock that fails"));
    use_the_kernel_clock();
}

// What the clock of this executable does while a session wait polls.
enum class ClockDuringWait : std::uint8_t {
    Kernel,  // the kernel answers each read
    Jumps,  // each poll moves the reading one hour on
    Fails,  // each read fails
};

// The trace points at which a wait traced its chain, the first two at most.
struct TracePoints {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The resource of a session that only waits.
struct WaitWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int value = 0;
};

// Opens a wait on the endpoint of a session, and polls it until it traced two
// times, under the clock plan.  It notes the two trace points.
[[nodiscard]] TracePoints trace_points_of_one_wait(ClockDuringWait plan) {
    namespace session = ::fixy::session;
    const fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto end = session::mint_session<session::Recv<int, session::End>, session::check::Enforced>(ctx, WaitWire{});
    TracePoints traced{};
    {
        session::watch::wait_scope wait{end.watch_endpoint()};
        // Two times the trace points of the second trace, so a wait that never
        // traces ends too.
        constexpr std::uint64_t kTracePoints =
            2 * (session::watch::suspect_after_trace_points + session::watch::confirm_after_trace_points);
        std::uint64_t polls = 0;
        while (traced.second == 0 && wait.trace_points() < kTracePoints) {
            ++polls;
            if (plan == ClockDuringWait::Jumps) give_each_read(static_cast<std::time_t>(polls * 3600), 0);
            if (plan == ClockDuringWait::Fails) fail_each_read(Errno::einval);
            wait.poll(ctx);
            const std::uint64_t last = wait.last_trace_point();
            if (traced.first == 0) {
                traced.first = last;
            } else if (last != traced.first) {
                traced.second = last;
            }
        }
    }
    use_the_kernel_clock();
    std::move(end).detach(session::detach_reason::TestInstrumentation{});
    return traced;
}

// The watch of a session wait reads no clock.  The count of the pauses of a
// wait decides when it traces, and a sleep counts as the pauses that it stands
// for.  So each wait traces at the same trace points as the wait before it, and
// a clock that jumps or fails changes none of them.
void expect_traces_as(Tally& tally, TracePoints expected, ClockDuringWait plan) {
    const TracePoints traced = trace_points_of_one_wait(plan);
    if (traced.first == expected.first && traced.second == expected.second) return;
    ::fixy::report(::fixy::Sink::Err,
                   "the session watch, clock plan {}: the wait traced at the trace points {} and {}, and it must "
                   "trace at {} and {}\n",
                   static_cast<int>(plan), traced.first, traced.second, expected.first, expected.second);
    tally.expect(false);
}

void session_watch_traces_at_its_pause_count(Tally& tally) {
    namespace watch = ::fixy::session::watch;
    // The most trace points that one sleep passes.
    constexpr std::uint64_t kOfOneSleep = 1
                                        + ::foundation::os::Nap::longest().microseconds() * 1000
                                              / ::foundation::os::kDozePauseNanos / watch::pauses_per_trace_point;
    const TracePoints traced = trace_points_of_one_wait(ClockDuringWait::Kernel);
    tally.expect(traced.first >= watch::suspect_after_trace_points
                 && traced.first <= watch::suspect_after_trace_points + kOfOneSleep);
    tally.expect(traced.second >= traced.first + watch::confirm_after_trace_points
                 && traced.second <= traced.first + watch::confirm_after_trace_points + kOfOneSleep);
    expect_traces_as(tally, traced, ClockDuringWait::Kernel);
    expect_traces_as(tally, traced, ClockDuringWait::Jumps);
    expect_traces_as(tally, traced, ClockDuringWait::Fails);
}

}  // namespace

int main() {
    Tally tally;
    g_vdso_clock = ::fixy::time::plant_clock(kTest, ::fixy::none);
    use_the_kernel_clock();
    realtime_reader_refuses_what_it_cannot_stamp(tally);
    monotonic_reader_gives_no_floor_for_a_failed_read(tally);
    sleeper_gives_the_error_of_a_failed_call(tally);
    read_of_a_clock_the_kernel_refuses_gives_its_error(tally);
    plant_gives_the_clock_before_it(tally);
    owned_time_is_the_time_of_each_clock(tally);
    transaction_stamps_read_no_clock(tally);
    session_watch_traces_at_its_pause_count(tally);
    if (tally.failures != 0) {
        ::fixy::report(::fixy::Sink::Err, "test_clock_failed_read: {} check(s) failed\n", tally.failures);
        return 1;
    }
    ::fixy::check::pass(kTest, "test_clock_failed_read: all cases passed\n");
    return 0;
}
