// A call returns only after each member left it, in the executions of some small programs.
//
// The programs use the words, the mailboxes and the slot of fixy/concurrent/RangeCall.h.  A
// pool starts threads, which the model checker does not model, so the programs take the
// steps of a caller and of a member themselves, in the order of run_call, run_ranges_,
// take_back_tickets_, wait_call_ and run_ticket_ of fixy/concurrent/WorkerPool.h.  So a
// change of these functions needs the same change here.  The wake of a caller that parks
// belongs to test/model/test_model_sleep_roster.cpp.
//
// The count of a call holds one part for each ticket and nothing for a grain.  So the
// programs look for a member that still runs a grain after the call returned.  The caller
// ends the frame of its call with a plain write, and each grain reads it, so such a member
// is a data race.  A grain adds one to a plain number of its own, so a grain that two
// members run, or none, is a failure too.
//
// A program can change one step of the end, and the search then finds the member that the
// call did not wait for.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/RangeCall.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/core/SharedRow.h>
#include <foundation/os/FpControl.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
using cc::Ticket;
using model::expect_failure;
using model::expect_success;
using model::is_large_run;

// The step of the end of a call that a program changes.
enum class Changed : std::uint8_t {
    none,
    // A member settles its ticket before it runs its grains.
    settle_before_the_grains,
    // The caller returns after its sweep, when each word is empty, and it does not wait for
    // the count.
    return_after_the_sweep,
};

constexpr std::size_t kMostGrains = 4;

template <std::uint32_t Ranges, Changed Step>
class Yard;

// What the job of a call gets from a member: the yard, and the range of its ticket.  The job
// captures the words of the call only.
template <std::uint32_t Ranges, Changed Step>
struct Part final {
    Yard<Ranges, Step>& yard;
    std::uint32_t range = 0;
};

// One call of Ranges ranges with a caller and one worker for each other range.  Its plain
// numbers have no lock, so the race detector of the model checker sees each step that comes
// too early.
template <std::uint32_t Ranges, Changed Step>
class Yard final {
public:
    explicit Yard(model::Run run) noexcept : run_{run} {}
    Yard(Yard const&) = delete("the threads of a program name this object");
    Yard& operator=(Yard const&) = delete("the threads of a program name this object");

    // The caller: the whole call, and then the end of its frame.
    void call(std::size_t grains) noexcept {
        cc::CallWords<Ranges> const words{grains, Ranges};
        auto job = [&words](Part<Ranges, Step>& part) noexcept { part.yard.run_ranges(words, part.range); };
        ::foundation::SoleWriterProof<Yard, cc::CallOpener> const proof{};
        slot_.open(typename Slot::OpenKey{proof}, job, Ranges - 1, ::foundation::os::FpControlWord::at_process_start());
        for (std::uint32_t range = 1; range < Ranges; ++range)
            run_.require(mailbox_(range).try_post(Ticket::of(0, 0, range)), "an empty mailbox refuses a ticket");
        run_ranges(words, 0);
        for (std::uint32_t range = 1; range < Ranges; ++range) {
            if (mailbox_(range).try_take_back(Ticket::of(0, 0, range))) static_cast<void>(slot_.settle(1));
        }
        if constexpr (Step != Changed::return_after_the_sweep) {
            while (!slot_.is_settled())
                CRUCIBLE_SPIN_PAUSE;
        }
        is_open_ = false;
    }

    // The worker of a range looks at its mailbox one time.
    void serve(std::uint32_t range) noexcept {
        for (Ticket const ticket : mailbox_(range).take()) {
            if constexpr (Step == Changed::settle_before_the_grains) static_cast<void>(slot_.settle(1));
            Part<Ranges, Step> part{.yard = *this, .range = ticket.range()};
            slot_.run(part);
            if constexpr (Step != Changed::settle_before_the_grains) static_cast<void>(slot_.settle(1));
        }
    }

    // After the threads: each grain ran one time.
    void finish(std::size_t grains) const noexcept {
        for (::fixy::Index<kMostGrains> const grain : ::fixy::IndexRange<kMostGrains>{})
            run_.require(runs_.at(grain) == (grain.raw() < grains ? 1U : 0U), "a grain did not run one time");
    }

    // The job of a member: the front of its own range, then the back of each other one.
    void run_ranges(cc::CallWords<Ranges> const& words, std::uint32_t own) noexcept {
        auto const run = [this](cc::GrainSpan span) noexcept {
            run_span_(span);
            return true;
        };
        auto const empty = []() noexcept { return false; };
        while (words.take_front(own).match(run, empty)) {}
        for (std::uint32_t step = 1; step < Ranges; ++step) {
            while (words.take_back((own + step) % Ranges).match(run, empty)) {}
        }
    }

private:
    using Slot = cc::RangeSlot<Part<Ranges, Step>, Yard>;

    [[nodiscard]] cc::Mailbox& mailbox_(std::uint32_t range) noexcept {
        return mailboxes_.at(::fixy::Index<Ranges>::check(range).expect("a range has a mailbox"));
    }

    void run_span_(cc::GrainSpan span) noexcept {
        for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain) {
            run_.require(is_open_, "a member runs a grain of a call that returned");
            ::fixy::Index<kMostGrains> const at =
                ::fixy::Index<kMostGrains>::check(grain).expect("a grain of the call");
            runs_.set(at, runs_.at(at) + 1);
        }
    }

    model::Run run_;
    Slot slot_{};
    ::foundation::core::SharedRow<cc::Mailbox, Ranges> mailboxes_{};
    bool is_open_ = true;
    ::fixy::FixedArray<std::uint32_t, kMostGrains> runs_{};
};

// A caller and one worker.  The worker can take a grain from the back of range 0, or the
// caller one from the back of range 1.
template <Changed Step, std::size_t Grains>
void run_two_ranges(model::Run run) noexcept {
    Yard<2, Step> yard{run};
    run.threads([&]() noexcept { yard.call(Grains); }, [&]() noexcept { yard.serve(1); });
    yard.finish(Grains);
}

// A caller and two workers.  A worker can hold a grain of the range of the other one when
// the caller finds each word empty and takes that ticket back.
template <Changed Step>
void run_three_ranges(model::Run run) noexcept {
    Yard<3, Step> yard{run};
    run.threads([&]() noexcept { yard.call(3); }, [&]() noexcept { yard.serve(1); }, [&]() noexcept { yard.serve(2); });
    yard.finish(3);
}

}  // namespace

int main() {
    constexpr ::fixy::TextView kRace{"a data race"};
    // Three threads have too many executions, so their search has a bound.  A green answer
    // holds for the executions with at most so many preemptions.
    model::Limits const bounded{.preemptions = is_large_run() ? 3U : 2U};
    expect_success("two ranges of one grain", run_two_ranges<Changed::none, 2>);
    expect_success("two ranges of two grains", run_two_ranges<Changed::none, 4>);
    expect_success("three ranges", run_three_ranges<Changed::none>, bounded);
    expect_failure("a member that settles before its grains", kRace,
                   run_two_ranges<Changed::settle_before_the_grains, 2>);
    expect_failure("a caller that returns after its sweep", kRace, run_two_ranges<Changed::return_after_the_sweep, 2>);
    return 0;
}
