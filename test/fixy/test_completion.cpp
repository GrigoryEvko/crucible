// Tests of the completion of one request (fixy/concurrent/Completion.h).
//
//   end_before_the_wait     The filler fills first.  try_take gives the completion back before the
//                           fill, and wait gives the value and the held object after it.
//   end_with_a_loan_of_the_process
//                           The end is the Ref of an object that lives as long as the process.
//   wait_for_a_thread       A thread in the role of the outside writes the held buffer through its
//                           address, and it fills with a report.  The waiter reads each word of the
//                           report and of the buffer.  One policy parks at once and one spins, so
//                           the runs take both paths of the wait.
//   poll_for_a_thread       The same with try_take in a loop, for a caller that must not block.
//   end_inside_of_the_start The thread writes and fills before the body of try_start returns.
//   start_after_a_refusal   The outside refuses the request, and the source and the buffer come back.  The
//                           second try starts it.
//   give_up_after_a_refusal The caller takes its buffer after a refusal and starts nothing.
//   start_no_request        The body starts no request.
//   lose_a_completion       A holder loses the completion, and the process ends before the buffer.
//   lose_a_filler           The outside loses the filler while the waiter waits, and the process ends.
//   collect_the_own_end     The waiter fills its own cell in the steps of its wait, through a place that
//                           hides the type of the cell.
//   lose_a_place            A place ends with a filler, and the process ends.
//   fill_an_empty_place     A place with no filler cannot fill, and the process ends.
//   wake_beside_a_mutex     The kernel refuses the wake of the filler with einval.  It does so when the
//                           cell ended and a mutex with priority inheritance has its address.  The
//                           program goes on.  A host that refuses the filter of the test skips the case.
//
// test_slot_right_last_touch ends the cell while the thread of its filler still runs.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../filtered_call.h"
#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;
using ::slot_rig::run_two_sides;
using ::slot_rig::WorkerCtx;
using c::operator""_us;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr std::uint32_t kTurns = 500;
constexpr std::size_t kReportWords = 24;

using ParkAtOnce = c::SpinFor<0_us>;
using LongSpin = c::SpinFor<10000_us>;

// What the outside says at the end of a request: more than one line of words, so a waiter that
// reads too early sees an old one.
struct Report final {
    ::fixy::FixedArray<std::uint64_t, kReportWords> words{};

    [[nodiscard]] static Report of(std::uint64_t mark) noexcept {
        Report report{};
        report.words.fill(mark);
        return report;
    }
    [[nodiscard]] bool is_of(std::uint64_t mark) const noexcept {
        for (std::uint64_t const word : words)
            if (word != mark) return false;
        return true;
    }
};

struct BufferTag final {
    using permission_row = eff::Row<>;
};

// A buffer of four words that a request uses.
[[nodiscard]] ::fixy::HeapArray<std::uint32_t> buffer_of(std::uint32_t mark) noexcept {
    return ::foundation::core::mint_heap_array(eff::testing::test().alloc,
                                               ::foundation::core::HeapCount<std::uint32_t>::constant<4>(), mark);
}

[[nodiscard]] bool is_buffer_of(::fixy::HeapArray<std::uint32_t> const& buffer, std::uint32_t mark) noexcept {
    std::size_t found = 0;
    for (std::uint32_t const word : buffer.view())
        found += word == mark ? 1 : 0;
    return found == 4;
}

// The answer of an outside to the start of a request with this filler.
template <class Filler>
using Answer = ::fixy::Result<::fixy::Unit, Filler>;

// The completion of a request that the outside took.
template <class Completion, class NotStarted>
[[nodiscard]] Completion expect_started(::fixy::Result<Completion, NotStarted> answer) noexcept {
    return std::move(answer).match(
        [](Completion completion) noexcept { return completion; },
        [](NotStarted) noexcept -> Completion { ::fixy::fatal("the outside refused the request"); });
}

// The source and the buffer of a request that the outside refused.
template <class Completion, class NotStarted>
[[nodiscard]] NotStarted expect_refused(::fixy::Result<Completion, NotStarted> answer) noexcept {
    return std::move(answer).match(
        [](Completion) noexcept -> NotStarted { ::fixy::fatal("the outside took the request"); },
        [](NotStarted not_started) noexcept { return not_started; });
}

void end_before_the_wait() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    std::uint32_t const got = c::mint_completion<ParkAtOnce, std::uint32_t>([&ctx](auto& cell, auto source) noexcept {
        auto [completion, filler] = std::move(source).hold(buffer_of(7U));
        CRUCIBLE_TEST_ASSERT(kTest, !cell.is_full());
        using Running = decltype(completion);
        Running still_running = std::move(completion)
                                    .try_take(eff::testing::test().nondet)
                                    .match([](auto) noexcept -> Running { ::fixy::fatal("nobody filled the cell"); },
                                           [](Running running) noexcept { return running; });
        static_cast<void>(std::move(filler).fill(ctx, 41U));
        CRUCIBLE_TEST_ASSERT(kTest, cell.is_full());
        auto [value, own_buffer] = std::move(still_running).wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, is_buffer_of(own_buffer, 7U));
        return value + 1;
    });
    CRUCIBLE_TEST_ASSERT(kTest, got == 42U);
}

// The two outcomes of a request, which live as long as the process.
struct Outcome final {
    std::uint64_t mark = 0;
};
constexpr Outcome kRefused{};
constexpr Outcome kFinished{.mark = 3};

// The end of a request is a loan of an object of the process.  The waiter reads the object after
// the filler gave the loan, and no thread writes it.
void end_with_a_loan_of_the_process() noexcept {
    using Loan = ::fixy::Ref<Outcome const, ::fixy::StaticStorageBrand>;
    WorkerCtx const ctx{eff::testing::bg()};
    std::uint64_t const mark = c::mint_completion<ParkAtOnce, Loan>([&ctx](auto& /*cell*/, auto source) noexcept {
        auto [completion, filler] = std::move(source).hold(buffer_of(3U));
        static_cast<void>(std::move(filler).fill(ctx, ::fixy::ref_of_static<^^kFinished>()));
        auto [end, own_buffer] = std::move(completion).wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, is_buffer_of(own_buffer, 3U));
        CRUCIBLE_TEST_ASSERT(kTest, !::fixy::same_object(end, ::fixy::ref_of_static<^^kRefused>()));
        return end->mark;
    });
    CRUCIBLE_TEST_ASSERT(kTest, mark == 3);
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[outside-writes-the-buffer]: a request writes a buffer through its address")
// The words of a buffer as the outside knows them: an address and a count.  The stores are plain, so
// ThreadSanitizer sees a waiter that reads the buffer with no order after them.
class OutsideWrite final {
    std::uintptr_t address_ = 0;
    std::size_t count_ = 0;

public:
    explicit OutsideWrite(::fixy::HeapArray<std::uint32_t> const& buffer) noexcept
        : address_{reinterpret_cast<std::uintptr_t>(&*buffer.view().begin())}, count_{buffer.view().size()} {}

    void write_each_word(std::uint32_t mark) const noexcept {
        for (std::size_t place = 0; place < count_; ++place)
            reinterpret_cast<std::uint32_t*>(address_)[place] = mark;
    }
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

template <class Policy>
void wait_for_a_thread(std::uint32_t mark) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    bool const is_whole = c::mint_completion<Policy, Report>([&ctx, mark](auto& /*cell*/, auto source) noexcept {
        bool has_the_mark = false;
        auto buffer = buffer_of(0U);
        OutsideWrite const request{buffer};
        auto token = perm::mint_permission_root<BufferTag>();
        ::fixy::Record held{std::move(buffer), std::move(token)};
        auto [completion, filler] = std::move(source).hold(std::move(held));
        auto outside = [mark, request, own_filler = std::move(filler)](auto const& own_ctx) mutable noexcept {
            request.write_each_word(mark);
            static_cast<void>(std::move(own_filler).fill(own_ctx, Report::of(mark)));
        };
        auto waiter = [&ctx, &has_the_mark, mark, own = std::move(completion)]() mutable noexcept {
            auto [report, back] = std::move(own).wait(ctx);
            auto [own_buffer, own_token] = std::move(back);
            ::foundation::linear::drop(std::move(own_token));
            has_the_mark = report.is_of(mark) && is_buffer_of(own_buffer, mark);
        };
        run_two_sides(ctx, std::move(outside), std::move(waiter));
        return has_the_mark;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_whole);
}

// The body of the start waits until the cell is full.  So the whole request, with its end, lies inside of the call of
// the start, and the completion finds an end that came before it.
template <class Policy>
void end_inside_of_the_start(std::uint32_t mark) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    bool const is_whole = c::mint_completion<Policy, Report>([&ctx, mark](auto& cell, auto source) noexcept {
        auto submit = [&ctx, &cell, mark](auto& held, auto filler) noexcept -> Answer<decltype(filler)> {
            auto outside = [mark, request = OutsideWrite{held},
                            own_filler = std::move(filler)](auto const& own_ctx) mutable noexcept {
                request.write_each_word(mark);
                static_cast<void>(std::move(own_filler).fill(own_ctx, Report::of(mark)));
            };
            run_two_sides(ctx, std::move(outside), [&cell]() noexcept {
                while (!cell.is_full())
                    CRUCIBLE_SPIN_PAUSE;
            });
            return ::fixy::Unit{};
        };
        auto completion = expect_started(std::move(source).try_start(buffer_of(0U), submit));
        CRUCIBLE_TEST_ASSERT(kTest, cell.is_full());
        auto [report, own_buffer] = std::move(completion).wait(ctx);
        return report.is_of(mark) && is_buffer_of(own_buffer, mark);
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_whole);
}

void poll_for_a_thread(std::uint32_t mark) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    bool const is_whole = c::mint_completion<ParkAtOnce, Report>([&ctx, mark](auto& /*cell*/, auto source) noexcept {
        bool has_the_mark = false;
        auto buffer = buffer_of(0U);
        OutsideWrite const request{buffer};
        auto [completion, filler] = std::move(source).hold(std::move(buffer));
        auto outside = [mark, request, own_filler = std::move(filler)](auto const& own_ctx) mutable noexcept {
            request.write_each_word(mark);
            static_cast<void>(std::move(own_filler).fill(own_ctx, Report::of(mark)));
        };
        using Running = decltype(completion);
        auto poller = [&has_the_mark, mark, own = std::move(completion)]() mutable noexcept {
            ::fixy::Option<Running> held = ::fixy::some(std::move(own));
            for (;;) {
                ::fixy::Option<Running> running =
                    held.take()
                        .expect("the loop holds the completion")
                        .try_take(eff::testing::test().nondet)
                        .match(
                            [&has_the_mark, mark](auto ended) noexcept -> ::fixy::Option<Running> {
                                has_the_mark = ended.at(::foundation::core::index<0>()).is_of(mark)
                                            && is_buffer_of(ended.at(::foundation::core::index<1>()), mark);
                                return ::fixy::none;
                            },
                            [](Running still) noexcept { return ::fixy::some(std::move(still)); });
                if (running.is_none()) return;
                held.fill(running.take().expect("the test before this line found the completion"));
                CRUCIBLE_SPIN_PAUSE;
            }
        };
        run_two_sides(ctx, std::move(outside), std::move(poller));
        return has_the_mark;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_whole);
}

// An outside on the thread of the caller.  It refuses each request while it has no room, and it keeps the filler of
// the request that it took.
struct SmallQueue final {
    std::uint32_t room = 0;
    std::uint32_t asked = 0;
    c::FillerPlace<std::uint32_t> filler{};
};

void start_after_a_refusal() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    SmallQueue queue{};
    std::uint32_t const got = c::mint_completion<ParkAtOnce, std::uint32_t>([&](auto& cell, auto source) noexcept {
        auto submit = [&cell, &queue](auto& held, auto filler) noexcept -> Answer<decltype(filler)> {
            CRUCIBLE_TEST_ASSERT(kTest, !cell.has_no_open_request() && is_buffer_of(held, 9U));
            ++queue.asked;
            if (queue.room == 0) return ::fixy::err(std::move(filler));
            --queue.room;
            queue.filler.put(std::move(filler));
            return ::fixy::Unit{};
        };
        auto [same_source, same_buffer] = expect_refused(std::move(source).try_start(buffer_of(9U), submit));
        CRUCIBLE_TEST_ASSERT(kTest, cell.has_no_open_request() && is_buffer_of(same_buffer, 9U));
        queue.room = 1;
        auto completion = expect_started(std::move(same_source).try_start(std::move(same_buffer), submit));
        CRUCIBLE_TEST_ASSERT(kTest, !cell.has_no_open_request() && !queue.filler.is_empty());
        queue.filler.fill(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), 5U);
        auto [value, own_buffer] = std::move(completion).wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, is_buffer_of(own_buffer, 9U));
        return value;
    });
    CRUCIBLE_TEST_ASSERT(kTest, got == 5U && queue.asked == 2);
}

// The caller gives the request up after a refusal.  It gets its buffer and ends the source.
void give_up_after_a_refusal() noexcept {
    auto const own_buffer = c::mint_completion<ParkAtOnce, std::uint32_t>([](auto& cell, auto source) noexcept {
        auto refuse = [](auto& /*held*/, auto filler) noexcept -> Answer<decltype(filler)> {
            return ::fixy::err(std::move(filler));
        };
        auto [same_source, same_buffer] = expect_refused(std::move(source).try_start(buffer_of(9U), refuse));
        CRUCIBLE_TEST_ASSERT(kTest, cell.has_no_open_request());
        static_cast<void>(std::move(same_source).start_none());
        return std::move(same_buffer);
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_buffer_of(own_buffer, 9U));
}

void start_no_request() noexcept {
    static_cast<void>(c::mint_completion<ParkAtOnce, std::uint32_t>(
        [](auto& /*cell*/, auto source) noexcept { static_cast<void>(std::move(source).start_none()); }));
}

// A holder whose member returns early, so its right is lost and no rule sees it (the lost rights).
template <class Right>
struct ForgetfulHolder final {
    Right right;

    template <class End>
    void finish(bool is_early, End const& end) && noexcept {
        if (is_early) return;
        end(std::move(right));
    }
};

// A buffer whose own end is a different death, so the test sees which one comes first.
class LastBuffer final {
    bool is_here_ = true;

public:
    LastBuffer() noexcept = default;
    LastBuffer(LastBuffer&& from) noexcept : is_here_{::fixy::exchange(from.is_here_, false)} {}
    LastBuffer(LastBuffer const&) = delete("a buffer has one owner");
    LastBuffer& operator=(LastBuffer const&) = delete("a buffer has one owner");
    LastBuffer& operator=(LastBuffer&&) = delete("a buffer has one owner");
    ~LastBuffer() {
        if (is_here_) ::fixy::fatal("the buffer ended before the process");
    }
};

void lose_a_completion() noexcept {
    static_cast<void>(c::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        auto [completion, filler] = std::move(source).hold(LastBuffer{});
        ForgetfulHolder holder{std::move(completion)};
        std::move(holder).finish(true, [&ctx](auto own) noexcept { static_cast<void>(std::move(own).wait(ctx)); });
        static_cast<void>(std::move(filler).fill(ctx, 1U));
    }));
}

// The waiter collects the end itself.  Two cells of two types have their fillers in places of one type, and the end
// of the first request comes with the third step.
void collect_the_own_end() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::futex::FutexKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx);
    c::FillerPlace<std::uint32_t> near{};
    c::FillerPlace<std::uint32_t> far{};
    std::uint32_t const sum = c::mint_completion<ParkAtOnce, std::uint32_t>([&](auto& /*cell*/, auto source) noexcept {
        auto [completion, filler] = std::move(source).hold(buffer_of(7U));
        near.put(std::move(filler));
        std::uint32_t const inner =
            c::mint_completion<LongSpin, std::uint32_t>([&](auto& /*cell*/, auto other_source) noexcept {
                auto [other, other_filler] = std::move(other_source).hold(::fixy::Unit{});
                far.put(std::move(other_filler));
                CRUCIBLE_TEST_ASSERT(kTest, !near.is_empty() && !far.is_empty());
                far.fill(key, 5U);
                std::uint32_t steps = 0;
                auto [value, unit] = std::move(other).wait_by([&steps]() noexcept { ++steps; });
                CRUCIBLE_TEST_ASSERT(kTest, steps == 0);
                return value;
            });
        std::uint32_t steps = 0;
        auto [value, own_buffer] = std::move(completion).wait_by([&]() noexcept {
            ++steps;
            if (steps == 3) near.fill(key, 40U);
        });
        CRUCIBLE_TEST_ASSERT(kTest, steps == 3 && is_buffer_of(own_buffer, 7U));
        return value + inner;
    });
    CRUCIBLE_TEST_ASSERT(kTest, sum == 45U && near.is_empty() && far.is_empty());
}

void lose_a_place() noexcept {
    static_cast<void>(c::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        auto [completion, filler] = std::move(source).hold(::fixy::Unit{});
        {
            c::FillerPlace<std::uint32_t> place{};
            place.put(std::move(filler));
        }
        static_cast<void>(std::move(completion).wait_by([]() noexcept {}));
    }));
}

void fill_an_empty_place() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    c::FillerPlace<std::uint32_t> place{};
    place.fill(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), 1U);
}

// A wake comes only for a waiter that sleeps already.  So the turns go on until the kernel refused one.
void wake_beside_a_mutex() noexcept {
    namespace filter = ::crucible::test;
    WorkerCtx const ctx{eff::testing::bg()};
    ::fixy::Atomic<bool> is_filtered{true};
    ::fixy::Atomic<bool> is_refused{false};
    for (std::uint32_t turn = 0; turn < kTurns && is_filtered.load_acquire() && !is_refused.load_acquire(); ++turn) {
        std::uint32_t const got =
            c::mint_completion<ParkAtOnce, std::uint32_t>([&](auto& /*cell*/, auto source) noexcept {
                std::uint32_t ended = 0;
                auto [completion, filler] = std::move(source).hold(::fixy::Unit{});
                auto outside = [&is_filtered, &is_refused, turn,
                                own_filler = std::move(filler)](auto const& own_ctx) mutable noexcept {
                    is_filtered.store_release(filter::refuse_late_wakes());
                    std::uint32_t const before = filter::count_late_wakes();
                    static_cast<void>(std::move(own_filler).fill(own_ctx, turn));
                    is_refused.store_release(filter::count_late_wakes() != before);
                };
                auto waiter = [&ctx, &ended, own = std::move(completion)]() mutable noexcept {
                    auto [value, unit] = std::move(own).wait(ctx);
                    ended = value;
                };
                run_two_sides(ctx, std::move(outside), std::move(waiter));
                return ended;
            });
        CRUCIBLE_TEST_ASSERT(kTest, got == turn);
    }
    CRUCIBLE_TEST_ASSERT(kTest, !is_filtered.load_acquire() || is_refused.load_acquire());
}

void lose_a_filler() noexcept {
    static_cast<void>(c::mint_completion<ParkAtOnce, std::uint32_t>([](auto& /*cell*/, auto source) noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        auto [completion, filler] = std::move(source).hold(::fixy::Unit{});
        auto outside = [own_filler = std::move(filler)](auto const& own_ctx) mutable noexcept {
            ForgetfulHolder holder{std::move(own_filler)};
            std::move(holder).finish(
                true, [&own_ctx](auto own) noexcept { static_cast<void>(std::move(own).fill(own_ctx, 1U)); });
        };
        auto waiter = [&ctx, own = std::move(completion)]() mutable noexcept {
            static_cast<void>(std::move(own).wait(ctx));
        };
        run_two_sides(ctx, std::move(outside), std::move(waiter));
    }));
}

}  // namespace

int main() {
    end_before_the_wait();
    end_with_a_loan_of_the_process();
    start_after_a_refusal();
    give_up_after_a_refusal();
    start_no_request();
    ::fixy::check::expect_dies(kTest, lose_a_completion, "fatal invariant failed: !end_.is_open()");
    ::fixy::check::expect_dies(kTest, lose_a_filler, "fatal invariant failed: !cell_.is_bound()");
    collect_the_own_end();
    wake_beside_a_mutex();
    ::fixy::check::expect_dies(kTest, lose_a_place, "fatal invariant failed: is_empty()");
    ::fixy::check::expect_dies(kTest, fill_an_empty_place, "fatal invariant failed: !is_empty()");
    for (std::uint32_t turn = 0; turn < kTurns; ++turn) {
        wait_for_a_thread<ParkAtOnce>(2 * turn + 1);
        wait_for_a_thread<LongSpin>(2 * turn + 1);
        end_inside_of_the_start<ParkAtOnce>(2 * turn + 1);
        poll_for_a_thread(2 * turn + 1);
    }
    ::fixy::check::pass(kTest, "test_completion: PASSED\n");
    return 0;
}
