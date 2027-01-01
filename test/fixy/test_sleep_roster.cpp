// Tests of the sleep and the wake of fixy/concurrent/SleepRoster.h.
//
// Each test runs the workers of a roster through run_beside_each, and the
// continuation on the calling thread posts the jobs.  A job is one unit of a
// shared count, which a search takes with a compare-and-swap.  The poster
// tells a lost wake from a slow one by the state of the roster, with no
// clock: each worker parks with its bit in the sleeper map, and the job is
// still there.  Each wait of the poster also has a failure bound of the
// monotonic clock, so a defect ends the test with the name of the wait and
// does not hang it.  No pass depends on the bound.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Ctx.h>

#include "../bounded_wait.h"

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::bounded_wait::wait_for;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};
constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

// A context of a worker or of the poster, which may use the futex.
using RosterCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kMostWorkers = 16;
using Roster = cc::SleepRoster<kMostWorkers>;

// The budget of a worker that parks with no spin, and the budget of a worker
// that spins until it finds work or a post comes: its time never passes, and it
// has no sign of a lost core.
constexpr ::foundation::os::WaitBudget kNoSpin = ::foundation::os::WaitBudget::zero();
constexpr ::foundation::os::WaitBudget kEndlessSpin = ::foundation::os::WaitBudget::of(
    ::foundation::os::SpinCounterTicks{std::uint64_t{1} << 62}, ::foundation::os::kLeastCheckPauses,
    ::foundation::os::SpinCounterTicks{std::uint64_t{0}});

// What a search took.
enum class Took : std::uint8_t {
    job,
    stop,
};

// The jobs of a run and the end of the run, which the workers and the poster
// share through atomics.
struct Board {
    Atomic<std::uint64_t> available{0};
    Atomic<std::uint64_t> taken{0};
    Atomic<std::uint32_t> taker{0};
    Atomic<bool> is_stopped{false};
    Atomic<bool> is_held{false};
    // The pauses of worker 0 before it enters the roster, as a thread that
    // the host starts late under load.
    Atomic<std::uint64_t> late_start{0};
    // True when the jobs lie in a place that only a search of the wide reach
    // looks at.
    Atomic<bool> is_far{false};
    // While it holds, a worker that took a job stays busy with it.
    Atomic<bool> is_busy{false};
    // The looks at the jobs that the ends of the searches made.
    Atomic<std::uint64_t> looks{0};
    // The searches of the own reach, which only the spin before a park makes.
    Atomic<std::uint64_t> own_searches{0};

    // A search: a stop, a job of the count, or no value.  A worker that the
    // test holds spins in its search while it holds, so it stays a searcher.
    [[nodiscard]] ::fixy::Option<Took> search(std::uint32_t worker, cc::SearchReach reach) noexcept {
        if (is_stopped.load_acquire()) return ::fixy::some(Took::stop);
        while (worker == 0 && is_held.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
        if (reach == cc::SearchReach::own) static_cast<void>(own_searches.fetch_add_acq_rel(1));
        if (is_far.load_acquire() && reach != cc::SearchReach::wide) return ::fixy::none;
        std::uint64_t count = available.load_acquire();
        while (count > 0) {
            if (available.cas_seq_cst(count, count - 1).is_ok()) {
                taker.store_release(worker);
                return ::fixy::some(Took::job);
            }
            count = available.load_acquire();
        }
        return ::fixy::none;
    }
};

// True when the job of the board is lost: each worker counts as sleeping,
// then the sleeper map holds each worker, then the job is still there.  A
// worker that the state counts as sleeping and that the map holds parks until
// a wake claims its bit.  The poster is the only thread that claims a bit,
// and it claims none while it waits.  A worker that left its park between the
// first two reads set its bit after a search past the publish, so it or
// another worker took the job before the third read.  So the three reads in
// this order show a wake that no worker gets.
[[nodiscard]] bool is_wake_lost(Roster const& roster, Board const& board) noexcept {
    std::uint32_t const workers = roster.workers();
    if (roster.counts(kSnapshot).sleeping != workers) return false;
    if (roster.count_marked_sleepers(kSnapshot) != workers) return false;
    return board.available.load_acquire() > 0;
}

// The end of the wait of the poster for one job.
enum class JobEnd : std::uint8_t {
    taken,
    // A lost wake: no worker took the job, and no worker takes it.
    lost,
};

// Waits until a worker took the job of the count taken, or until the wake of
// the job is lost.  The poster claims no bit while it waits.
[[nodiscard]] JobEnd wait_for_job(Roster const& roster, Board const& board, std::uint64_t taken) noexcept {
    JobEnd end = JobEnd::taken;
    auto const has_ended = [&roster, &board, taken, &end]() noexcept {
        if (board.taken.load_acquire() == taken) return true;
        if (!is_wake_lost(roster, board)) return false;
        end = JobEnd::lost;
        return true;
    };
    wait_for("the take of a job, or the park of each worker with the job left", has_ended);
    return end;
}

// Runs count workers of roster on board, and gives the value of the poster,
// which runs on the calling thread beside them.  A worker that took a job posts
// the jobs that it leaves, as the member of a pool does.  The poster stops the
// run and wakes each worker at its end.
template <std::size_t Count, class Poster>
[[nodiscard]] auto run_workers(Roster& roster, Board& board, Poster const& poster) {
    auto const worker = [&roster, &board](::fixy::thread::BesideIndex index) noexcept {
        RosterCtx const ctx{eff::testing::bg()};
        auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx);
        auto const count_left = [&board](std::uint32_t most) noexcept {
            static_cast<void>(board.looks.fetch_add_acq_rel(1));
            std::uint64_t const left = ::fixy::min(board.available.load_acquire(), std::uint64_t{most});
            return ::fixy::narrow<std::uint32_t>(left).expect("at most most jobs");
        };
        std::uint32_t const self = index.raw();
        if (self == 0) {
            for (std::uint64_t pause = 0; pause < board.late_start.load_acquire(); ++pause)
                CRUCIBLE_SPIN_PAUSE;
        }
        Roster::Seat seat = roster.claim_seat(cc::RosterWorker{self});
        while (true) {
            Took const took =
                seat.find_work(ctx,
                               [&board, self](cc::SearchReach reach) noexcept { return board.search(self, reach); })
                    .expect("a search of the run gives a value");
            if (took == Took::stop) break;
            roster.wake_for_left_jobs(key, cc::RosterWorker{self}, count_left);
            static_cast<void>(board.taken.fetch_add_acq_rel(1));
            while (board.is_busy.load_acquire() && !board.is_stopped.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        }
        std::move(seat).release();
    };
    auto const continuation = [&roster, &board, &poster]() noexcept {
        RosterCtx const ctx{eff::testing::bg()};
        auto const result = poster(ctx);
        board.is_stopped.store_release(true);
        roster.wake_each(ctx);
        return result;
    };
    return ::fixy::thread::run_beside_each(RosterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                           ::fixy::thread::BesideCount<Count>::check(Count).expect("a full count"),
                                           worker, continuation)
        .expect("the test starts the workers of the roster");
}

// The places of count workers in one group of one node.
template <std::size_t Count>
[[nodiscard]] ::fixy::FixedArray<cc::WorkerPlace, Count> one_group() noexcept {
    return ::fixy::FixedArray<cc::WorkerPlace, Count>{};
}

// A word of the Philox stream of a seed at a position.
[[nodiscard]] std::uint32_t delay_word(std::uint64_t seed, std::uint64_t position) noexcept {
    ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(position, seed);
    return block.at(::foundation::core::index<0>());
}

// The posts of one race.  A sleep that ignores a post loses a wake after some thousand posts in a release build.  A
// sanitizer makes each step of a worker longer, so most races meet such a sleep after some hundred posts there.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr std::uint64_t kPostsOfARace = 1000;
#else
constexpr std::uint64_t kPostsOfARace = 3000;
#endif

// The delay of a race before the post of a job: up to 4,095 pauses, from one word of the stream of the seed.
void pause_before(std::uint64_t seed, std::uint64_t job) noexcept {
    std::uint32_t const pauses = delay_word(seed, job) % 4096;
    for (std::uint32_t pause = 0; pause < pauses; ++pause)
        CRUCIBLE_SPIN_PAUSE;
}

// How a poster of the race posts a job.
enum class PostRule : std::uint8_t {
    // Publish the job, then post: the protocol.
    publish_then_post,
    // Read the searching count, publish the job, and post only when the read
    // saw no searcher.  A searcher can fall asleep between the read and the
    // publish, so this rule loses a wake.
    skip_when_seen_searching,
};

// The place of the jobs of a race: each search looks at a near place, and only
// a search of the wide reach looks at a far one.
enum class JobPlace : std::uint8_t {
    near,
    far,
};

// Posts jobs one at a time with a delay of a Philox stream before each, and
// waits for each job to be taken.  The workers spin for the budget before a
// park.  Gives the count of the jobs whose wake was lost.  The race stops at the
// first lost wake.
[[nodiscard]] std::uint64_t race_posts(PostRule rule, JobPlace place, ::foundation::os::WaitBudget budget,
                                       std::uint64_t seed, std::uint64_t jobs) {
    auto const places = one_group<4>();
    Roster roster{places.view(), budget};
    Board board{};
    board.is_far.store_release(place == JobPlace::far);
    auto const poster = [&roster, &board, rule, seed, jobs](RosterCtx const& ctx) noexcept {
        std::uint64_t lost = 0;
        for (std::uint64_t job = 0; job < jobs && lost == 0; ++job) {
            pause_before(seed, job);
            cc::RosterCounts const seen = roster.counts(kSnapshot);
            static_cast<void>(board.available.fetch_add_acq_rel(1));
            if (rule == PostRule::publish_then_post || seen.searching == 0) {
                roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
            }
            if (wait_for_job(roster, board, job + 1) == JobEnd::lost) ++lost;
        }
        return lost;
    };
    return run_workers<4>(roster, board, poster);
}

// The delays of the races lie on both sides of the budget of the process, so
// posts meet workers in the spin, in the steps to the park and in the park.
void test_no_wake_is_lost() {
    constexpr std::uint64_t kJobs = kPostsOfARace;
    std::uint64_t lost = 0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        lost += race_posts(PostRule::publish_then_post, JobPlace::near, kNoSpin, seed, kJobs);
        lost += race_posts(PostRule::publish_then_post, JobPlace::near,
                           ::foundation::os::wait_budget_of_process(kSnapshot), seed, kJobs);
    }
    CRUCIBLE_FATAL_INVARIANT(lost == 0);
    ::fixy::check::pass(kTestRunner, "  8 races of {} posts against 4 workers lose no wake\n", kJobs);
}

// A post of a job that only a search of the wide reach sees loses no wake:
// the last search before a park has the wide reach, so the worker sees the
// job, or the post moves the counter that the worker watches.
void test_no_wake_of_a_far_job_is_lost() {
    constexpr std::uint64_t kJobs = 1000;
    std::uint64_t lost = 0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        lost += race_posts(PostRule::publish_then_post, JobPlace::far, kNoSpin, seed, kJobs);
        lost += race_posts(PostRule::publish_then_post, JobPlace::far,
                           ::foundation::os::wait_budget_of_process(kSnapshot), seed, kJobs);
    }
    CRUCIBLE_FATAL_INVARIANT(lost == 0);
    ::fixy::check::pass(kTestRunner, "  8 races of {} posts of far jobs against 4 workers lose no wake\n", kJobs);
}

// A worker in the spin before its park takes a far job after its post, which
// moves the counter, and it takes a near job that no post announced, with a
// search of the own reach.  It parks for neither, so no job costs a futex wake.
void test_a_spinning_worker_takes_each_job_with_no_wake() {
    constexpr std::uint64_t kJobs = 200;
    auto const places = one_group<1>();
    Roster roster{places.view(), kEndlessSpin};
    Board board{};
    auto const poster = [&roster, &board](RosterCtx const& ctx) noexcept {
        bool has_lost = false;
        for (std::uint64_t job = 0; job < kJobs && !has_lost; ++job) {
            bool const is_far = job % 2 == 0;
            board.is_far.store_release(is_far);
            std::uint64_t const before = board.own_searches.load_acquire();
            wait_for("a search of the own reach in the spin of the worker",
                     [&board, before]() noexcept { return board.own_searches.load_acquire() > before; });
            static_cast<void>(board.available.fetch_add_acq_rel(1));
            if (is_far) roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
            has_lost = wait_for_job(roster, board, job + 1) == JobEnd::lost;
        }
        return !has_lost && roster.counts(kSnapshot).sleeping == 0;
    };
    bool const has_taken_each = run_workers<1>(roster, board, poster);
    CRUCIBLE_FATAL_INVARIANT(has_taken_each);
    CRUCIBLE_FATAL_INVARIANT(roster.count_wakes(kSnapshot) == 0);
    ::fixy::check::pass(kTestRunner, "  a worker in the spin before its park takes {} jobs with no wake\n", kJobs);
}

// A worker with the zero budget parks after its wide search with no search of
// the own reach, before each of its parks.  Each job comes while the worker
// sleeps, so each job costs one futex wake.
void test_a_worker_with_the_zero_budget_parks_with_no_spin() {
    constexpr std::uint64_t kJobs = 50;
    auto const places = one_group<1>();
    Roster roster{places.view(), kNoSpin};
    Board board{};
    auto const poster = [&roster, &board](RosterCtx const& ctx) noexcept {
        bool has_lost = false;
        for (std::uint64_t job = 0; job < kJobs && !has_lost; ++job) {
            wait_for("the park of the worker", [&roster]() noexcept { return roster.counts(kSnapshot).sleeping == 1; });
            static_cast<void>(board.available.fetch_add_acq_rel(1));
            roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
            has_lost = wait_for_job(roster, board, job + 1) == JobEnd::lost;
        }
        return !has_lost;
    };
    bool const has_taken_each = run_workers<1>(roster, board, poster);
    CRUCIBLE_FATAL_INVARIANT(has_taken_each);
    CRUCIBLE_FATAL_INVARIANT(board.own_searches.load_acquire() == 0);
    CRUCIBLE_FATAL_INVARIANT(roster.count_wakes(kSnapshot) >= kJobs);
    ::fixy::check::pass(kTestRunner, "  a worker with the zero budget parks before each of {} jobs with no spin\n",
                        kJobs);
}

// What one worker asked before it found work: the questions for its reason to stay, and the
// searches of the own reach after the reason ended.
struct StayCounts final {
    std::uint32_t questions = 0;
    std::uint32_t searches_after = 0;
};

// The counts of a search with a reason that holds for the first questions, up to held.  The
// work comes at the question with the number of work, or, for zero, at the search number 20
// of the own reach after the reason ended.  One thread runs, so a park ends no more.
[[nodiscard]] StayCounts find_work_beside_a_reason(::foundation::os::WaitBudget spin, ::foundation::os::WaitBudget stay,
                                                   std::uint32_t held, std::uint32_t work) noexcept {
    auto const places = one_group<1>();
    Roster roster{places.view(), spin, stay};
    RosterCtx const ctx{eff::testing::bg()};
    Roster::Seat seat = roster.claim_seat(cc::RosterWorker{0});
    StayCounts counts{};
    auto const search = [&counts, held, work](cc::SearchReach reach) noexcept -> ::fixy::Option<int> {
        if (reach != cc::SearchReach::own) return ::fixy::none;
        if (work != 0) return counts.questions >= work ? ::fixy::some(1) : ::fixy::none;
        bool const has_ended = counts.questions > held || held == 0;
        if (has_ended && ++counts.searches_after == 20) return ::fixy::some(1);
        return ::fixy::none;
    };
    int const found =
        seat.find_work(ctx, search, [&counts, held]() noexcept { return ++counts.questions <= held; }).expect("work");
    std::move(seat).release();
    CRUCIBLE_FATAL_INVARIANT(found == 1 && roster.count_wakes(kSnapshot) == 0);
    return counts;
}

// A worker with a reason stays awake with no spin budget, and it finds work that comes while
// the reason holds.  When the reason ends, its spin starts, and work of that time finds it
// awake too.  A roster with no budget for a stay never asks for the reason.
void test_a_worker_with_a_reason_stays_awake() {
    CRUCIBLE_FATAL_INVARIANT(find_work_beside_a_reason(kNoSpin, kEndlessSpin, 40, 12).questions >= 12);
    StayCounts const after = find_work_beside_a_reason(kEndlessSpin, kEndlessSpin, 8, 0);
    CRUCIBLE_FATAL_INVARIANT(after.questions >= 9 && after.searches_after == 20);
    CRUCIBLE_FATAL_INVARIANT(find_work_beside_a_reason(kEndlessSpin, kNoSpin, 0, 0).questions == 0);
    ::fixy::check::pass(kTestRunner, "  a worker with a reason stays awake, and it spins when the reason ends\n");
}

// Runs one worker with a reason that holds for held questions, and posts one job after the
// park of the worker.  True when the post woke the worker and it took the job.
[[nodiscard]] bool wake_after_a_stay(::foundation::os::WaitBudget spin, ::foundation::os::WaitBudget stay,
                                     std::uint32_t held) noexcept {
    auto const places = one_group<1>();
    Roster roster{places.view(), spin, stay};
    Board board{};
    auto const worker = [&roster, &board, held](::fixy::thread::BesideIndex /*index*/) noexcept {
        RosterCtx const ctx{eff::testing::bg()};
        Roster::Seat seat = roster.claim_seat(cc::RosterWorker{0});
        std::uint32_t questions = 0;
        auto const search = [&board](cc::SearchReach reach) noexcept { return board.search(0, reach); };
        auto const reason = [&questions, held]() noexcept { return ++questions <= held; };
        Took const took = seat.find_work(ctx, search, reason).expect("a search of the run gives a value");
        if (took == Took::job) static_cast<void>(board.taken.fetch_add_acq_rel(1));
        std::move(seat).release();
    };
    auto const poster = [&roster, &board]() noexcept {
        RosterCtx const ctx{eff::testing::bg()};
        wait_for("the park of the worker", [&roster]() noexcept { return roster.counts(kSnapshot).sleeping == 1; });
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
        return wait_for_job(roster, board, 1) == JobEnd::taken;
    };
    bool const has_taken =
        ::fixy::thread::run_beside_each(RosterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                        ::fixy::thread::BesideCount<1>::check(1).expect("one worker"), worker, poster)
            .expect("the test starts the worker of the roster");
    return has_taken && roster.count_wakes(kSnapshot) >= 1;
}

// A stay ends in two ways.  A reason that holds past the budget of the stay sends the worker
// to its park with no spin: the budget of the spin never ends here, so a worker that spins
// after its stay never parks.  A reason that ends gives the worker the budget of the spin,
// which is zero in the second run: the budget of the stay never ends there, so a worker that
// stays with no reason never parks.
void test_the_two_ends_of_a_stay_lead_to_a_park() {
    constexpr ::foundation::os::WaitBudget kShortStay = ::foundation::os::WaitBudget::of(
        ::foundation::os::SpinCounterTicks{std::uint64_t{1}}, ::foundation::os::kLeastCheckPauses,
        ::foundation::os::SpinCounterTicks{std::uint64_t{0}});
    CRUCIBLE_FATAL_INVARIANT(wake_after_a_stay(kEndlessSpin, kShortStay, std::uint32_t{1} << 30));
    CRUCIBLE_FATAL_INVARIANT(wake_after_a_stay(kNoSpin, kEndlessSpin, 8));
    ::fixy::check::pass(kTestRunner, "  a stay ends in a park when its budget passes and when its reason ends\n");
}

// The reach of each round of one call before its first park: near for each
// round, and wide for the last search before the park.
void test_the_last_search_before_a_park_is_wide() {
    constexpr std::uint32_t kSearches = Roster::kRoundsUntilSleepy + 1;
    auto const places = one_group<1>();
    Roster roster{places.view(), kNoSpin};
    RosterCtx const ctx{eff::testing::bg()};
    Roster::Seat seat = roster.claim_seat(cc::RosterWorker{0});
    std::uint32_t searches = 0;
    std::uint32_t mismatches = 0;
    std::uint32_t const count =
        seat.find_work(ctx,
                       [&searches, &mismatches](cc::SearchReach reach) noexcept -> ::fixy::Option<std::uint32_t> {
                           bool const is_last = searches == Roster::kRoundsUntilSleepy;
                           if (is_last != (reach == cc::SearchReach::wide)) ++mismatches;
                           ++searches;
                           if (searches < kSearches) return ::fixy::none;
                           return ::fixy::some(searches);
                       })
            .expect("the last search gives a value");
    std::move(seat).release();
    CRUCIBLE_FATAL_INVARIANT(count == kSearches && mismatches == 0);
    CRUCIBLE_FATAL_INVARIANT(roster.count_wakes(kSnapshot) == 0);
    ::fixy::check::pass(kTestRunner, "  the last of {} searches before a park has the wide reach\n", kSearches);
}

// The race sees a lost wake: a poster that skips the post when it saw a
// searcher before it published loses one.  The runs go on with the next seed
// until one loses a wake, up to kPlantSeedsMost seeds.
void test_the_race_sees_a_lost_wake() {
    constexpr std::uint64_t kJobs = 3000;
    constexpr std::uint64_t kPlantSeedsMost = 64;
    std::uint64_t lost = 0;
    std::uint64_t seed = 0;
    while (lost == 0 && seed < kPlantSeedsMost) {
        ++seed;
        lost += race_posts(PostRule::skip_when_seen_searching, JobPlace::near, kNoSpin, seed, kJobs);
    }
    CRUCIBLE_FATAL_INVARIANT(lost > 0);
    ::fixy::check::pass(kTestRunner, "  a poster that skips the post when it saw a searcher lost a wake by seed {}\n",
                        seed);
}

// Sixteen workers in two groups of eight.  With each worker asleep, a post of
// a worker of a group wakes one worker of that group, and one post makes one
// futex wake.
void test_a_post_wakes_one_sleeper_of_the_group_of_the_poster() {
    ::fixy::FixedArray<cc::WorkerPlace, kMostWorkers> places{};
    for (::fixy::Index<kMostWorkers> const at : ::foundation::core::IndexRange<kMostWorkers>{}) {
        std::uint16_t const group = ::fixy::narrow<std::uint16_t>(at.raw() / 8).expect("a group of 16 workers");
        places.set(at, cc::WorkerPlace{.group = cc::PlaceGroup{group}, .node = cc::PlaceNode{0}});
    }
    Roster roster{places.view(), kNoSpin};
    Board board{};
    struct Takers {
        std::uint32_t second_group = 0;
        std::uint32_t first_group = 0;
        std::uint64_t wakes = 0;
    };
    auto const poster = [&roster, &board](RosterCtx const& ctx) noexcept {
        Takers takers{};
        auto const are_all_asleep = [&roster]() noexcept { return roster.counts(kSnapshot).sleeping == kMostWorkers; };
        wait_for("the sleep of each of 16 workers", are_all_asleep);
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        roster.post(ctx, ::fixy::some(cc::RosterWorker{12}), cc::PostedJobs{1}, cc::QueueBefore::empty);
        wait_for("the take of the job of worker 12", [&board]() noexcept { return board.taken.load_acquire() == 1; });
        takers.second_group = board.taker.load_acquire();
        wait_for("the sleep of each of 16 workers after the first job", are_all_asleep);
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        roster.post(ctx, ::fixy::some(cc::RosterWorker{3}), cc::PostedJobs{1}, cc::QueueBefore::empty);
        wait_for("the take of the job of worker 3", [&board]() noexcept { return board.taken.load_acquire() == 2; });
        takers.first_group = board.taker.load_acquire();
        takers.wakes = roster.count_wakes(kSnapshot);
        return takers;
    };
    Takers const takers = run_workers<kMostWorkers>(roster, board, poster);
    CRUCIBLE_FATAL_INVARIANT(takers.second_group >= 8 && takers.second_group < 16);
    CRUCIBLE_FATAL_INVARIANT(takers.first_group < 8);
    CRUCIBLE_FATAL_INVARIANT(takers.wakes == 2);
    ::fixy::check::pass(kTestRunner, "  two posts into 16 sleepers wake one worker of the group of each poster\n");
}

// A post of one job into an empty queue while a worker searches makes no
// futex call: the searcher takes the job.  late_start delays worker 0, as a
// loaded host starts a thread late.
[[nodiscard]] bool post_while_worker_zero_searches(std::uint64_t late_start) {
    auto const places = one_group<4>();
    Roster roster{places.view(), kNoSpin};
    Board board{};
    board.is_held.store_release(true);
    board.late_start.store_release(late_start);
    auto const poster = [&roster, &board](RosterCtx const& ctx) noexcept {
        // Three workers sleep and one searches.  Worker 0 cannot sleep while
        // the test holds it in its search, so the searcher is worker 0.  A
        // wait for the sleepers alone can post before worker 0 entered the
        // roster, and the post then wakes a sleeper, as the protocol asks.
        wait_for("the sleep of three workers beside the held searcher", [&roster]() noexcept {
            cc::RosterCounts const counts = roster.counts(kSnapshot);
            return counts.sleeping == 3 && counts.searching == 1;
        });
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
        std::uint64_t const wakes_at_post = roster.count_wakes(kSnapshot);
        board.is_held.store_release(false);
        wait_for("the take of the job by the searcher",
                 [&board]() noexcept { return board.taken.load_acquire() == 1; });
        return wakes_at_post == 0 && roster.count_wakes(kSnapshot) == 0 && board.taker.load_acquire() == 0;
    };
    return run_workers<4>(roster, board, poster);
}

void test_a_post_while_a_worker_searches_makes_no_wake() {
    CRUCIBLE_FATAL_INVARIANT(post_while_worker_zero_searches(0));
    CRUCIBLE_FATAL_INVARIANT(post_while_worker_zero_searches(std::uint64_t{1} << 22));
    ::fixy::check::pass(kTestRunner,
                        "  a post while a worker searches makes no futex wake, also when it starts late\n");
}

// Worker 0 searches but the test holds it, as a searcher that lost its CPU.
// A post of jobs into a queue that held work, or of more jobs than the
// searchers, wakes sleepers, so the jobs end while worker 0 is held.  Gives
// true when each job ended with worker 0 held, with the wakes of the rule.
[[nodiscard]] bool post_past_a_held_searcher(cc::PostedJobs jobs, cc::QueueBefore before,
                                             std::uint64_t expected_wakes) {
    auto const places = one_group<4>();
    Roster roster{places.view(), kNoSpin};
    Board board{};
    board.is_held.store_release(true);
    auto const poster = [&roster, &board, jobs, before](RosterCtx const& ctx) noexcept {
        wait_for("the sleep of three workers beside the held searcher", [&roster]() noexcept {
            cc::RosterCounts const counts = roster.counts(kSnapshot);
            return counts.sleeping == 3 && counts.searching == 1;
        });
        static_cast<void>(board.available.fetch_add_acq_rel(jobs.raw()));
        roster.post(ctx, ::fixy::none, jobs, before);
        wait_for("the take of each job past the held searcher",
                 [&board, jobs]() noexcept { return board.taken.load_acquire() == jobs.raw(); });
        bool const is_held_still = board.is_held.load_acquire();
        std::uint64_t const wakes = roster.count_wakes(kSnapshot);
        board.is_held.store_release(false);
        return ::fixy::Record{is_held_still, wakes};
    };
    auto const [is_held_still, wakes] = run_workers<4>(roster, board, poster);
    return is_held_still && wakes == expected_wakes;
}

void test_a_post_past_the_searchers_wakes_a_sleeper() {
    CRUCIBLE_FATAL_INVARIANT(post_past_a_held_searcher(cc::PostedJobs{1}, cc::QueueBefore::holding, 1));
    CRUCIBLE_FATAL_INVARIANT(post_past_a_held_searcher(cc::PostedJobs{2}, cc::QueueBefore::empty, 1));
    CRUCIBLE_FATAL_INVARIANT(post_past_a_held_searcher(cc::PostedJobs{3}, cc::QueueBefore::holding, 3));
    ::fixy::check::pass(kTestRunner,
                        "  a post into a queue that held work, or past the searchers, wakes sleepers while a searcher "
                        "is held\n");
}

// Two posts into empty queues count one searcher, and wake nobody.  Worker 0
// is the searcher, which the test holds until both posts ended.  It takes one
// job and stays busy with it.  So it must wake a sleeper for the job that it
// leaves, and the three sleepers need one wake for it.
void test_the_last_searcher_wakes_a_sleeper_for_a_left_job() {
    auto const places = one_group<4>();
    Roster roster{places.view(), kNoSpin};
    Board board{};
    board.is_held.store_release(true);
    board.is_busy.store_release(true);
    auto const poster = [&roster, &board](RosterCtx const& ctx) noexcept {
        wait_for("the sleep of three workers beside the held searcher", [&roster]() noexcept {
            cc::RosterCounts const counts = roster.counts(kSnapshot);
            return counts.sleeping == 3 && counts.searching == 1;
        });
        for (std::uint32_t post = 0; post < 2; ++post) {
            static_cast<void>(board.available.fetch_add_acq_rel(1));
            roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
        }
        std::uint64_t const wakes_at_posts = roster.count_wakes(kSnapshot);
        board.is_held.store_release(false);
        wait_for("the take of the job that a busy searcher left",
                 [&board]() noexcept { return board.taken.load_acquire() == 2; });
        return wakes_at_posts == 0 && roster.count_wakes(kSnapshot) == 1;
    };
    CRUCIBLE_FATAL_INVARIANT(run_workers<4>(roster, board, poster));
    ::fixy::check::pass(kTestRunner, "  the last searcher that leaves wakes one sleeper for the job that it leaves\n");
}

// The end of a search looks at the jobs only after a post beside a sleeper, and
// a sleep ends that.  Three jobs come one at a time to four sleepers.  The
// first and the third have no post, only a wake of one slot, as a ticket of a
// pool has.  So the workers that take them make no look.  The worker that takes
// the second one, which has a post, makes one look.  Each worker sleeps again
// between two jobs, so the third job sees the end of the mark.
void test_only_a_post_beside_a_sleeper_costs_a_look() {
    auto const places = one_group<4>();
    Roster roster{places.view(), kNoSpin};
    Board board{};
    auto const poster = [&roster, &board](RosterCtx const& ctx) noexcept {
        auto const wait_for_sleep_after = [&roster, &board](std::uint64_t taken) noexcept {
            wait_for("the sleep of four workers with each job taken", [&roster, &board, taken]() noexcept {
                return board.taken.load_acquire() == taken && roster.counts(kSnapshot).sleeping == 4
                    && roster.count_marked_sleepers(kSnapshot) == 4;
            });
            return board.looks.load_acquire();
        };
        static_cast<void>(wait_for_sleep_after(0));
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        roster.wake_one(ctx, cc::RosterWorker{1});
        std::uint64_t const looks_with_no_post = wait_for_sleep_after(1);
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        roster.post(ctx, ::fixy::none, cc::PostedJobs{1}, cc::QueueBefore::empty);
        std::uint64_t const looks_after_a_post = wait_for_sleep_after(2);
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        roster.wake_one(ctx, cc::RosterWorker{2});
        std::uint64_t const looks_after_a_sleep = wait_for_sleep_after(3);
        return looks_with_no_post == 0 && looks_after_a_post == 1 && looks_after_a_sleep == 1;
    };
    CRUCIBLE_FATAL_INVARIANT(run_workers<4>(roster, board, poster));
    ::fixy::check::pass(kTestRunner, "  the end of a search looks at the jobs only after a post beside a sleeper\n");
}

// Raises jobs for the one worker of a roster one at a time, with a delay of a
// Philox stream before each, and wakes its slot with wake_one.  Gives the
// count of the jobs whose wake was lost.  The race stops at the first lost
// wake.
[[nodiscard]] std::uint64_t race_wakes_of_one_slot(std::uint64_t seed, std::uint64_t jobs) {
    auto const places = one_group<1>();
    Roster roster{places.view(), kNoSpin};
    Board board{};
    auto const poster = [&roster, &board, seed, jobs](RosterCtx const& ctx) noexcept {
        std::uint64_t lost = 0;
        for (std::uint64_t job = 0; job < jobs && lost == 0; ++job) {
            pause_before(seed, job);
            static_cast<void>(board.available.fetch_add_acq_rel(1));
            roster.wake_one(ctx, cc::RosterWorker{0});
            if (wait_for_job(roster, board, job + 1) == JobEnd::lost) ++lost;
        }
        return lost;
    };
    return run_workers<1>(roster, board, poster);
}

void test_no_wake_of_one_slot_is_lost() {
    constexpr std::uint64_t kJobs = kPostsOfARace;
    std::uint64_t lost = 0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        lost += race_wakes_of_one_slot(seed, kJobs);
    }
    CRUCIBLE_FATAL_INVARIANT(lost == 0);
    ::fixy::check::pass(kTestRunner, "  4 races of {} wakes of one slot lose no wake\n", kJobs);
}

// How a waker names the worker that it wakes.
enum class WakeSteps : std::uint8_t {
    // wake_one for worker 1.
    one_call,
    // announce_jobs, then wake_sleeper for worker 0 and for worker 1.
    apart,
};

// A wake of the slot of a worker wakes it also while another worker searches,
// where a post makes no wake.  Worker 0 searches while the test holds it, and
// worker 1 sleeps.  The wake of the slot of worker 1 makes one futex wake, and
// worker 1 takes the job.  With the steps apart, the announce sees a sleeper,
// and the wake of worker 0 gives false, because worker 0 does not sleep.
[[nodiscard]] bool wake_worker_one_past_a_searcher(WakeSteps steps) {
    auto const places = one_group<2>();
    Roster roster{places.view(), kNoSpin};
    Board board{};
    board.is_held.store_release(true);
    auto const poster = [&roster, &board, steps](RosterCtx const& ctx) noexcept {
        wait_for("the sleep of worker 1 beside the held searcher", [&roster]() noexcept {
            cc::RosterCounts const counts = roster.counts(kSnapshot);
            return counts.sleeping == 1 && counts.searching == 1;
        });
        static_cast<void>(board.available.fetch_add_acq_rel(1));
        bool has_woken_the_sleeper = true;
        if (steps == WakeSteps::one_call) {
            roster.wake_one(ctx, cc::RosterWorker{1});
        } else {
            auto const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx);
            bool const has_sleeper = roster.announce_jobs();
            bool const has_woken_searcher = roster.wake_sleeper(key, cc::RosterWorker{0});
            has_woken_the_sleeper = has_sleeper && !has_woken_searcher && roster.wake_sleeper(key, cc::RosterWorker{1});
        }
        wait_for("the take of the job by worker 1", [&board]() noexcept { return board.taken.load_acquire() == 1; });
        bool const is_taker_one = board.taker.load_acquire() == 1 && roster.count_wakes(kSnapshot) == 1;
        board.is_held.store_release(false);
        return is_taker_one && has_woken_the_sleeper;
    };
    return run_workers<2>(roster, board, poster);
}

void test_a_wake_of_one_slot_wakes_its_worker_while_another_searches() {
    CRUCIBLE_FATAL_INVARIANT(wake_worker_one_past_a_searcher(WakeSteps::one_call));
    CRUCIBLE_FATAL_INVARIANT(wake_worker_one_past_a_searcher(WakeSteps::apart));
    ::fixy::check::pass(kTestRunner, "  a wake of one slot wakes its sleeper while another worker searches\n");
}

// Two threads that park on one slot can lose a wake, so a worker has one
// live seat.  A second claim while the first seat lives ends the process, and
// so does a claim after a drop, which keeps the slot for the life of the
// roster.
void claim_a_seat_two_times() {
    auto const places = one_group<2>();
    Roster roster{places.view(), kNoSpin};
    Roster::Seat first = roster.claim_seat(cc::RosterWorker{1});
    Roster::Seat second = roster.claim_seat(cc::RosterWorker{1});
    std::move(second).release();
    std::move(first).release();
}

void claim_a_seat_after_a_drop() {
    auto const places = one_group<2>();
    Roster roster{places.view(), kNoSpin};
    Roster::Seat first = roster.claim_seat(cc::RosterWorker{1});
    ::foundation::linear::drop(std::move(first));
    Roster::Seat second = roster.claim_seat(cc::RosterWorker{1});
    std::move(second).release();
}

// An empty seat claims no slot, so its search ends the process before a park.
void find_work_through_an_empty_seat() {
    auto const places = one_group<2>();
    Roster roster{places.view(), kNoSpin};
    RosterCtx const ctx{eff::testing::bg()};
    Roster::Seat empty = roster.make_empty_seat();
    int const found =
        empty.find_work(ctx, [](cc::SearchReach /*reach*/) noexcept { return ::fixy::Option<int>{::fixy::some(7)}; })
            .expect("a found value");
    static_cast<void>(found);
    ::foundation::linear::drop(std::move(empty));
}

void test_a_worker_has_one_live_seat() {
    ::fixy::check::expect_dies(kTestRunner, claim_a_seat_two_times,
                               ::fixy::TextView{"a second seat of one worker of a SleepRoster"});
    ::fixy::check::expect_dies(kTestRunner, claim_a_seat_after_a_drop,
                               ::fixy::TextView{"a second seat of one worker of a SleepRoster"});
    ::fixy::check::expect_dies(kTestRunner, find_work_through_an_empty_seat, ::fixy::TextView{"channel_ != nullptr"});
    ::fixy::check::pass(kTestRunner, "  a worker has one live seat\n");
}

// A release gives the slot back: the next claim of the worker takes the seat
// again, and the new seat finds work through the slot.  The seats of two
// workers are apart.
void test_a_released_seat_is_claimed_again() {
    auto const places = one_group<2>();
    Roster roster{places.view(), kNoSpin};
    RosterCtx const ctx{eff::testing::bg()};
    Roster::Seat first = roster.claim_seat(cc::RosterWorker{0});
    Roster::Seat other = roster.claim_seat(cc::RosterWorker{1});
    std::move(first).release();
    Roster::Seat again = roster.claim_seat(cc::RosterWorker{0});
    CRUCIBLE_FATAL_INVARIANT(again.worker() == cc::RosterWorker{0});
    int const found =
        again.find_work(ctx, [](cc::SearchReach /*reach*/) noexcept { return ::fixy::Option<int>{::fixy::some(7)}; })
            .expect("a found value");
    CRUCIBLE_FATAL_INVARIANT(found == 7);
    std::move(again).release();
    std::move(other).release();
    ::fixy::check::pass(kTestRunner, "  a released seat is claimed again\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_sleep_roster:\n");
    test_no_wake_is_lost();
    test_the_last_search_before_a_park_is_wide();
    test_no_wake_of_a_far_job_is_lost();
    test_a_spinning_worker_takes_each_job_with_no_wake();
    test_a_worker_with_the_zero_budget_parks_with_no_spin();
    test_a_worker_with_a_reason_stays_awake();
    test_the_two_ends_of_a_stay_lead_to_a_park();
    test_the_race_sees_a_lost_wake();
    test_a_post_wakes_one_sleeper_of_the_group_of_the_poster();
    test_a_post_while_a_worker_searches_makes_no_wake();
    test_a_post_past_the_searchers_wakes_a_sleeper();
    test_the_last_searcher_wakes_a_sleeper_for_a_left_job();
    test_only_a_post_beside_a_sleeper_costs_a_look();
    test_no_wake_of_one_slot_is_lost();
    test_a_wake_of_one_slot_wakes_its_worker_while_another_searches();
    test_a_worker_has_one_live_seat();
    test_a_released_seat_is_claimed_again();
    ::fixy::check::pass(kTestRunner, "test_sleep_roster: ALL PASSED\n");
    return 0;
}
