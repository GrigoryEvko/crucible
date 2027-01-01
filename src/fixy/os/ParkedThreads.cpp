// The bodies of the parked threads of fixy/os/ParkedThreads.h: the life of the thread of a
// seat, the claim of a seat, and the state that a new body finds.

#include <fixy/os/ParkedThreads.h>

#include <fixy/os/LocalMemoryPolicy.h>
#include <foundation/ThreadLocalRef.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Report.h>
#include <foundation/os/FpControl.h>
#include <foundation/os/SleeperWait.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>
#include <utility>

namespace fixy::thread::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// Ends what a body left on its thread, as the end of a thread does (the state of a thread):
// the owners of the base in the order of their hooks, with the heap as the last one, and
// then the thread cells, the answer of the memory policy and the exception flags.
void end_state_of_body() noexcept {
    os::run_hooks_between_bodies();
    ::foundation::alloc::restart_heap_duty();
    ::foundation::clear_thread_cells();
    forget_policy_answer_();
    os::clear_fp_exception_flags();
}

// Ends the thread of a seat for good.  This use of a claim needs no position.
void end_thread_of(ParkedSeat::Claim claim) noexcept {
    claim.end_thread();
    std::move(claim).give_back();
}

}  // namespace

void ParkedCall::wait(core::Alloc alloc) const noexcept {
    os::wait_until_ended(left_, os::kShortSpin,
                         [alloc]() noexcept { return ::foundation::alloc::flush_thread_outbox(alloc); });
}

void ParkedSeat::tell_the_end_(ParkedSeat& seat) noexcept {
    if (!seat.is_in_body_) return;
    seat.is_in_body_ = false;
    core::ErasedCall const count_end = seat.count_end_;
    seat.turns_.end_body(SeatTurn::leave);
    count_end();
}

// The heap duty of the thread door covers the whole life of the thread, and
// end_state_of_body() starts it again after each body.
SeatTurn ParkedSeat::run_body_(KeptThreadState& state_of_start) noexcept {
    core::ErasedCall const work = work_;
    core::ErasedCall const count_end = count_end_;
    os::FpControlWord const own_control = os::FpControlWord::read();
    is_in_body_ = true;
    // A body can leave another control, as on a new thread.  So a body in the control of the
    // thread runs with no frame, whose test builds end the process for such a body.
    if (own_control.has_same_control(control_)) {
        work();
    } else {
        os::run_in_fp_control(control_, [&work]() noexcept { work(); });
    }
    // The body forked, and this is the child.  The seat, the call and its caller are copies that
    // no other thread uses, so the thread ends, as a new thread does behind its body.
    if (!state_of_start.is_in_its_process()) [[unlikely]] {
        is_in_body_ = false;
        return SeatTurn::leave;
    }
    bool const is_control_kept = os::FpControlWord::read().has_same_control(own_control);
    end_state_of_body();
    is_in_body_ = false;
    // A changed thread serves no second body (the state of a thread).
    bool const can_stay = is_control_kept && state_of_start.still_holds(CountsCpus::yes);
    SeatTurn const next = can_stay ? SeatTurn::body : SeatTurn::leave;
    turns_.end_body(next);
    count_end();
    return next;
}

void ParkedSeat::serve_(ParkedSeat& seat) noexcept {
    os::run_last_at_thread_exit(seat.end_).expect("the C library keeps the record of the end of a parked thread");
    KeptThreadState state_of_start{};
    for (;;) {
        SeatTurn const turn = seat.turns_.wait_for_turn(os::DozeSpin{}, seat.common_->keep);
        if (turn == SeatTurn::retire) return seat.retire_();
        if (turn == SeatTurn::leave || seat.run_body_(state_of_start) == SeatTurn::leave) return;
    }
}

void ParkedSeat::retire_() noexcept {
    ThreadOfSeat const own = name_;
    turns_.give_back();
    ThreadOfSeat const before = common_->last_retired.replace(own);
    // The seat itself can stand there, after a call joined its thread and started this one.
    if (before.names_no_thread() || before.position == own.position) return;
    for (auto const found : common_->seats.get(before.position)) {
        found->try_claim(before.position)
            .match(
                [before](Claim claim) noexcept {
                    if (claim.holds_ended_thread(before)) claim.end_thread();
                    std::move(claim).give_back();
                },
                []() noexcept {});
    }
}

bool ParkedSeat::Claim::needs_thread(StarterNumber starter) const noexcept {
    return !seat_->thread_.holds_thread() || seat_->turns_.has_no_thread_left() || seat_->starter_ != starter;
}

bool ParkedSeat::Claim::holds_ended_thread(ThreadOfSeat name) const noexcept {
    return seat_->thread_.holds_thread() && seat_->turns_.has_no_thread_left() && seat_->name_ == name;
}

core::Result<core::Unit, os::Errno> ParkedSeat::Claim::start_thread(SeatsInCommon const& common CRUCIBLE_LIFETIMEBOUND,
                                                                    StarterNumber starter) const noexcept {
    ParkedSeat& seat = *seat_;
    end_thread();
    seat.starter_ = starter;
    seat.common_ = __builtin_addressof(common);
    seat.name_ = ThreadOfSeat{.position = position_, .start = seat.name_.start + 1};
    return placed_thread_door::start<&ParkedSeat::thread_, &ParkedSeat::request_stop_>(
        seat.frame_, common.alloc, options_of_thread(common.options, position_), common.options.name, seat,
        core::ErasedCall::of<&ParkedSeat::serve_>(seat));
}

void ParkedSeat::Claim::end_thread() const noexcept {
    seat_->thread_.stop_and_join();
    seat_->turns_.begin_thread();
}

void ParkedSeat::Claim::call(core::ErasedCall work CRUCIBLE_LIFETIMEBOUND,
                             core::ErasedCall count_end CRUCIBLE_LIFETIMEBOUND,
                             os::FpControlWord control) const noexcept {
    seat_->work_ = work;
    seat_->count_end_ = count_end;
    seat_->control_ = control;
    seat_->turns_.give_body();
}

void ParkedSeat::Claim::join_and_give_back() && noexcept {
    if (seat_->turns_.has_no_thread_left()) [[unlikely]]
        end_thread();
    std::move(*this).give_back();
}

void ParkedSeat::Claim::give_back() && noexcept {
    ParkedSeat& seat = *seat_;
    seat_ = nullptr;
    seat.turns_.give_back();
}

void KeptThreadState::renew() noexcept {
    cpus_ = read_starter_cpus();
    mark_ = read_thread_mark();
}

bool KeptThreadState::still_holds(CountsCpus counts) noexcept {
    ThreadMark const now = read_thread_mark();
    if (now == mark_) return true;
    if (now.changes != mark_.changes) return false;
    if (counts == CountsCpus::yes && !(read_starter_cpus() == cpus_)) return false;
    mark_ = now;
    return true;
}

bool ParkedSource::try_begin_call() noexcept {
    if (!starter_.is_in_its_process()) [[unlikely]]
        return false;
    if (starter_.still_holds(common_.options.affinity.is_empty() ? CountsCpus::yes : CountsCpus::no)) return true;
    starter_.renew();
    starter_number_ = StarterNumber{starter_number_.raw() + 1};
    return true;
}

core::Result<core::Unit, os::Errno> ParkedSource::fill_seat(ParkedSeat::Claim const& claim) noexcept {
    if (!claim.needs_thread(starter_number_)) return core::Unit{};
    CRUCIBLE_TRY(started, claim.start_thread(common_, starter_number_));
    starter_.skip_own_start();
    return started;
}

// A thread that ends itself can hold the right to the seat of the one before it, and it joins
// that thread.  So the end of the owner takes each right before it touches a thread.
void ParkedSource::end_threads() const noexcept {
    if (!starter_.is_in_its_process()) [[unlikely]]
        return;
    for (ParkedSeat const& seat : common_.seats)
        seat.ask_to_leave();
    for (ParkedSeat& seat : common_.seats)
        end_thread_of(seat.claim(0));
}

}  // namespace fixy::thread::detail
