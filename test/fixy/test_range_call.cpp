// Tests of the ranges of a grain loop of fixy/concurrent/RangeCall.h.
//
// A range word gives each grain of its range to one take: the owner takes an
// eighth of the rest from the front, and each other member takes half of the
// rest from the back.  Three threads that take from the back while the owner
// takes from the front take each grain of a range one time.  A mailbox holds
// one ticket: a second post fails, its member takes the ticket one time, and
// the caller takes back only the ticket that it posted and that no member
// took.  A ticket keeps its caller, its depth and its range.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/RangeCall.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::foundation::core::Atomic;
using ::foundation::core::GrainId;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

// A context that starts the threads of a race.
using RaceCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

[[nodiscard]] cc::GrainSpan span_of(std::size_t first, std::size_t end) noexcept {
    return cc::GrainSpan{GrainId{first}, GrainId{end}};
}

// The takes of one thread: the owner takes an eighth of the rest from the
// front, a thief half of the rest from the back, and the takes of the front
// then cover the grains between the two, in order.
void test_the_takes_of_one_thread_cover_the_range() {
    cc::RangeWord const word{};
    word.open(span_of(3, 43));
    cc::GrainSpan const front = word.take_front().expect("a range of 40 grains");
    cc::GrainSpan const back = word.take_back().expect("a range of 35 grains");
    CRUCIBLE_FATAL_INVARIANT(front.first().raw() == 3 && front.end().raw() == 8);
    CRUCIBLE_FATAL_INVARIANT(back.first().raw() == 25 && back.end().raw() == 43);
    std::size_t next = front.end().raw();
    std::size_t takes = 0;
    bool is_in_order = true;
    while (true) {
        bool const has_taken = word.take_front().match(
            [&next, &is_in_order](cc::GrainSpan span) noexcept {
                is_in_order = is_in_order && span.first().raw() == next && span.grain_count() >= 1;
                next = span.end().raw();
                return true;
            },
            []() noexcept { return false; });
        if (!has_taken) break;
        ++takes;
    }
    CRUCIBLE_FATAL_INVARIANT(is_in_order && next == 25 && takes >= 2 && word.take_back().is_none());
    ::fixy::check::pass(kTestRunner, "  the takes of one thread cover a range of 40 grains in {} takes of the front\n",
                        takes + 1);
}

// The takes of four threads: the owner takes from the front, and three
// thieves take from the back at the same time.  Each grain goes to one take.
void test_racing_takes_give_each_grain_one_time() {
    constexpr std::size_t kGrains = 20000;
    for (std::uint32_t round = 0; round < 8; ++round) {
        cc::RangeWord const word{};
        word.open(span_of(0, kGrains));
        ::fixy::FixedArray<Atomic<bool>, kGrains> marks{};
        Atomic<std::uint64_t> duplicates{0};
        auto const mark = [&marks, &duplicates](cc::GrainSpan span) noexcept {
            for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain) {
                bool const was_marked =
                    marks.with_element(::fixy::Index<kGrains>::check(grain).expect("a grain of the range"),
                                       [](Atomic<bool>& seen) noexcept { return seen.exchange_acq_rel(true); });
                if (was_marked) static_cast<void>(duplicates.fetch_add_acq_rel(1));
            }
            return true;
        };
        auto const empty = []() noexcept { return false; };
        auto const thief = [&word, mark, empty](::fixy::thread::BesideIndex /*index*/) noexcept {
            while (word.take_back().match(mark, empty)) {}
        };
        auto const owner = [&word, mark, empty]() noexcept {
            while (word.take_front().match(mark, empty)) {}
            return true;
        };
        bool const has_run = ::fixy::thread::run_beside_each(
                                 RaceCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                 ::fixy::thread::BesideCount<3>::check(3).expect("three thieves"), thief, owner)
                                 .expect("the test starts the thieves");
        std::size_t missing = 0;
        for (::fixy::Index<kGrains> const at : ::foundation::core::IndexRange<kGrains>{}) {
            if (!marks.at(at).load_acquire()) ++missing;
        }
        CRUCIBLE_FATAL_INVARIANT(has_run && missing == 0 && duplicates.load_acquire() == 0);
    }
    ::fixy::check::pass(kTestRunner, "  8 races of an owner and 3 thieves take each of {} grains one time\n", kGrains);
}

// A mailbox holds one ticket.  The ticket of caller 0 at depth 0 for range 0
// is no empty mailbox: the held bit tells the two apart.
void test_a_mailbox_holds_one_ticket() {
    cc::Ticket const ticket = cc::Ticket::of(5, 3, 7);
    CRUCIBLE_FATAL_INVARIANT(ticket.caller() == 5 && ticket.depth() == 3 && ticket.range() == 7);
    cc::Mailbox mailbox{};
    CRUCIBLE_FATAL_INVARIANT(mailbox.take().is_none() && !mailbox.try_take_back(ticket));
    CRUCIBLE_FATAL_INVARIANT(mailbox.try_post(ticket) && !mailbox.try_post(cc::Ticket::of(6, 0, 1)));
    cc::Ticket const taken = mailbox.take().expect("the posted ticket");
    CRUCIBLE_FATAL_INVARIANT(taken.caller() == 5 && taken.depth() == 3 && taken.range() == 7);
    CRUCIBLE_FATAL_INVARIANT(mailbox.take().is_none() && !mailbox.try_take_back(ticket));
    CRUCIBLE_FATAL_INVARIANT(mailbox.try_post(ticket) && !mailbox.try_take_back(cc::Ticket::of(5, 3, 8)));
    CRUCIBLE_FATAL_INVARIANT(mailbox.try_take_back(ticket) && mailbox.take().is_none());
    cc::Ticket const first = cc::Ticket::of(0, 0, 0);
    CRUCIBLE_FATAL_INVARIANT(mailbox.try_post(first) && !mailbox.try_post(ticket));
    cc::Ticket const zero = mailbox.take().expect("the ticket of caller 0 at depth 0 for range 0");
    CRUCIBLE_FATAL_INVARIANT(zero.caller() == 0 && zero.depth() == 0 && zero.range() == 0);
    ::fixy::check::pass(kTestRunner, "  a mailbox holds one ticket, and the caller takes back only its own\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_range_call:\n");
    test_the_takes_of_one_thread_cover_the_range();
    test_racing_takes_give_each_grain_one_time();
    test_a_mailbox_holds_one_ticket();
    ::fixy::check::pass(kTestRunner, "test_range_call: ALL PASSED\n");
    return 0;
}
