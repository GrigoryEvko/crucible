#pragma once

// The engine of the model checker: the search over the executions of one body,
// and the operations of an execution (test/model/Runtime.h).
//
// Each operation of the program comes here from one fiber.  The fiber says which
// operation comes next, and it waits for its turn.  When each thread waits, the
// search chooses one, and its operation runs.  The memory model gives the messages
// that the operation can read, or the places where it can store, and the search
// chooses one of them.  All fibers run on one thread, so the engine needs no lock.
// test/model/Operation.h says which turns the search leaves out.
//
// The memory of the program holds the newest message of each atomic cell.  So a
// plain read of a cell, such as one after the end of the threads, reads it.  A
// plain write to a cell starts the cell again: the next atomic operation finds the
// written value as the first message.  The check of the races has shown by then
// that each thread knows that write.
//
// An address and a value are numbers here.  test/model/ProgramMemory.h reads and
// writes the memory behind them.

#include "Cells.h"
#include "Fibers.h"
#include "Memory.h"
#include "Operation.h"
#include "ProgramMemory.h"
#include "Races.h"
#include "Runtime.h"
#include "Search.h"
#include "SpinProbe.h"
#include "Storage.h"
#include "Trace.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// What a read-modify-write stores.
enum class Change : std::uint8_t {
    exchange,
    fetch_add,
    fetch_sub,
    fetch_and,
    fetch_or,
    fetch_xor,
};
[[nodiscard]] constexpr ::fixy::TextView name_of(Change change) noexcept {
    switch (change) {
        case Change::fetch_add:
            return "fetch_add";
        case Change::fetch_sub:
            return "fetch_sub";
        case Change::fetch_and:
            return "fetch_and";
        case Change::fetch_or:
            return "fetch_or";
        case Change::fetch_xor:
            return "fetch_xor";
        case Change::exchange:
        default:
            return "exchange";
    }
}
// The value that change stores with operand over before.
[[nodiscard]] constexpr std::uint64_t changed(Change change, std::uint64_t before, std::uint64_t operand) noexcept {
    switch (change) {
        case Change::fetch_add:
            return ::fixy::wrapping_add(before, operand);
        case Change::fetch_sub:
            return ::fixy::wrapping_sub(before, operand);
        case Change::fetch_and:
            return before & operand;
        case Change::fetch_or:
            return before | operand;
        case Change::fetch_xor:
            return before ^ operand;
        case Change::exchange:
        default:
            return operand;
    }
}

// The strength of a compare-and-swap, and its result.
enum class Strength : std::uint8_t {
    strong,
    weak,
};
struct Compared final {
    std::uint64_t before = 0;
    bool has_stored = false;
};

// The pauses of one thread at one place that went on at once.
struct IdlePlace final {
    Site site{std::uint64_t{0}};
    std::uint32_t pauses = 0;
};
// The places where one thread pauses.
using IdlePlaces = ::fixy::FixedArray<IdlePlace, 4>;

class Engine final {
public:
    [[nodiscard]] bool is_running() const noexcept { return is_running_; }

    [[nodiscard]] bool is_counter_still() const noexcept { return limits_.is_counter_still; }

    // Opens the page of a first write to the data of the program (SavedMemory of Fibers.h).
    [[nodiscard]] bool admit_write(Address address) const noexcept { return saved_.admit_write(address); }

    // Runs body in each execution up to the first failure.
    [[nodiscard]] Explored search(Limits limits, BodyRef const& body) noexcept {
        if (!limits.part.is_whole()
            && (limits.part.index >= limits.part.count || limits.preemptions == Limits::kNoBound))
            ::fixy::fatal("a part of a search has an index below its count, and a bound of the preemptions");
        prepare_(limits);
        search_ = Search{};
        probe_.start_search();
        Explored explored{};
        do {
            if (explored.executions + explored.repeats == limits.executions)
                ::fixy::fatal("a search of the model checker has more executions than its limit");
            run_(body);
            ++(is_repeat_ ? explored.repeats : explored.executions);
        } while (!has_failed_ && search_.advance());
        for (Wait const& wait : probe_.waits()) {
            if (has_failed_) break;
            aim_(wait.choices.view(), wait.pause);
            run_(body);
        }
        explored.failure = failure_();
        explored.steps = step_count_;
        saved_.restore();
        if (explored.executions == 0) ::fixy::fatal("a search of the model checker ended with no execution");
        return explored;
    }

    // Runs the one execution of choices, and keeps its steps for print_steps.  The choices name
    // each turn, so the part of the search changes nothing.
    [[nodiscard]] ::fixy::Option<Failure> replay(Limits limits, ::fixy::TextView choices,
                                                 BodyRef const& body) noexcept {
        limits.part = SearchPart{};
        prepare_(limits);
        ProbeText const text = split_probe(choices);
        aim_(text.choices, text.pause);
        is_traced_ = true;
        run_(body);
        is_traced_ = false;
        saved_.restore();
        return failure_();
    }
    void print_steps() const noexcept { trace_.print(); }

    // The body of the fiber that runs, and the end of its thread.
    [[noreturn]] void run_thread() noexcept {
        run_body(threads_.at(current_).body);
        // A hook can set the value of the key again.
        for (::fixy::Option<ExitHook> own = take_hook_(); own.is_some(); own = take_hook_()) {
            for (ExitHook const& hook : own)
                run_hook(hook);
        }
        if (probe_.is_passing()) fail_counted_spin_();
        if (current_ == ::fixy::index<0>()) {
            if (limits_.refuses_lost_blocks && storage_.has_live_block())
                fail("a block of the execution is live at its end");
            end_execution_();
        }
        set_state_(current_, State::ended);
        pass_turn_();
        ::fixy::unreachable();
    }

    // Runs hook at the end of the thread that runs, as the destructor of a thread key does.  The
    // base has one key, and a thread has one value of it, so a second hook replaces the first one.
    void set_exit_hook(ExitHook const& hook) noexcept { hooks_.set(current_, ::fixy::some(hook)); }

    // body lives until the end of the thread.
    void start_thread(BodyRef const& body) noexcept {
        ++started_;
        ThreadIndex const child = index_of_(started_);
        memory_.start_thread(current_, child);
        start_fiber_(child, body);
    }

    void join_threads() noexcept {
        if (probe_.is_passing()) fail_counted_spin_();
        set_state_(current_, State::joining);
        pass_turn_();
        for (; started_ != 0; --started_) {
            memory_.join_thread(current_, index_of_(started_));
            set_state_(index_of_(started_), State::absent);
        }
    }

    // A number below count that the search chooses for the program.
    [[nodiscard]] std::uint32_t pick(std::uint32_t count) noexcept { return choose_(count); }

    // Ends the execution with a failure.  reason keeps its first 256 characters.
    [[noreturn]] void fail(::fixy::TextView reason) noexcept {
        ReasonText text{};
        text.append(reason.prefix_up_to(ReasonText::capacity)).expect("the text has room for its own capacity");
        fail_with(text);
    }
    // The same, with a reason that the caller built.
    [[noreturn]] void fail_with(ReasonText const& reason) noexcept {
        has_failed_ = true;
        reason_ = reason;
        end_execution_();
    }

    // The operations.

    void access(Address address, std::size_t size, Access access, Site site) noexcept {
        record_(address, size, access, site);
        if (access == Access::plain_write) cells_.forget(address, size);
    }

    // malloc and free of the program.
    [[nodiscard]] Address take_block(std::size_t size, std::size_t alignment) noexcept {
        for (Address const block : storage_.take(size, alignment))
            return block;
        fail("an execution takes too much storage from the heap");
    }
    // False for a block of the C library, which only a caller outside an execution
    // can release.  The address zero is no block.
    [[nodiscard]] bool release_block(Address block, Site site) noexcept {
        if (block.raw() == 0) return true;
        if (!is_running_) return storage_.holds(block);
        note_access_("free", site);
        if (!storage_.holds(block)) fail("a free of a block that the execution did not take");
        for (std::size_t const size : storage_.release(block)) {
            for (Race const race : races_.release(block, size, current_, memory_.clock_of(current_)))
                fail_race_("a free", size, race, site);
            return true;
        }
        fail("a free of a block that is not live");
    }

    [[nodiscard]] std::uint64_t load(Address cell, WordSize size, Order order, Site site) noexcept {
        Operation const operation = arrive_(cell, size, Kind::load, order, site);
        MessageIndex const message = pick_message_(memory_.readable(current_, operation.location, order));
        // The order of the seq_cst operations can hide the message that the thread knows, and the
        // view can hold a message that the thread did not read.
        if (probe_.is_passing() && message != memory_.touched_by(current_, operation.location)) stop_repeat_();
        memory_.load(current_, operation.location, message, order);
        note_loaded_(operation.location);
        note_("load", site, operation, message);
        settle_(operation, false);
        return memory_.value_of(message);
    }

    void store(Address cell, WordSize size, std::uint64_t value, Order order, Site site) noexcept {
        Operation const operation = arrive_(cell, size, Kind::store, order, site);
        std::uint32_t const place = pick_(memory_.places(current_, operation.location, order));
        if (!memory_.store(current_, operation.location, value, place, order)) fail("an execution has too many stores");
        write_newest_(operation.location);
        note_("store", site, operation, memory_.seen_by(current_, operation.location));
        settle_(operation, true);
    }

    // A read-modify-write.  Gives the value that it read.
    std::uint64_t exchange(Address cell, WordSize size, Change change, std::uint64_t operand, Order order,
                           Site site) noexcept {
        Operation const operation = arrive_(cell, size, Kind::change, order, site);
        MessageIndex const message = pick_message_(memory_.changeable(current_, operation.location, order));
        std::uint64_t const before = memory_.value_of(message);
        exchange_(operation, message, cut_to(size, changed(change, before, operand)), order);
        note_(name_of(change), site, operation, message);
        return before;
    }

    // A success reads a message with the expected value whose successor is free.
    // A failure reads a message with another value.  A weak one can also fail on
    // the expected value, weak_failures times in one thread.
    [[nodiscard]] Compared compare_exchange(Address cell, WordSize size, std::uint64_t expected, std::uint64_t desired,
                                            Strength strength, Order success, Order failure, Site site) noexcept {
        Order const strongest = failure == Order::seq_cst ? failure : success;
        Operation const operation = arrive_(cell, size, Kind::change, strongest, site);
        ::fixy::FixedList<Outcome, 2 * kPlaces> outcomes{};
        for (MessageIndex const message : memory_.changeable(current_, operation.location, success)) {
            if (is_young_(message) && memory_.value_of(message) == expected)
                keep(outcomes, Outcome{.message = message, .has_stored = true});
        }
        bool const can_fail = strength == Strength::weak && threads_.at(current_).weak_failures < limits_.weak_failures;
        for (MessageIndex const message : memory_.readable(current_, operation.location, failure)) {
            if (is_young_(message) && (can_fail || memory_.value_of(message) != expected))
                keep(outcomes, Outcome{.message = message});
        }
        Outcome const chosen = pick_(outcomes);
        std::uint64_t const before = memory_.value_of(chosen.message);
        if (chosen.has_stored) {
            exchange_(operation, chosen.message, desired, success);
            note_("cas", site, operation, chosen.message);
            return Compared{.before = before, .has_stored = true};
        }
        if (before == expected) {
            Thread thread = threads_.at(current_);
            ++thread.weak_failures;
            threads_.set(current_, thread);
        }
        memory_.load(current_, operation.location, chosen.message, failure);
        note_loaded_(operation.location);
        note_("cas refused", site, operation, chosen.message);
        settle_(operation, false);
        return Compared{.before = before};
    }

    void fence(Order order, Site site) noexcept {
        require_room_(order);
        memory_.fence(current_, order);
        if (is_traced_) trace_.append(Step{.what = "fence", .site = site, .thread = current_, .order = order});
    }

    // The expedited barrier of the process.  Its fences stand at the places of the other threads,
    // so it takes a turn, and it is in conflict with each step of them (test/model/Operation.h).
    // A spin that the probe passes takes no turns.
    void barrier(Site site) noexcept {
        constexpr Operation kBarrier{.kind = Kind::barrier, .order = Order::seq_cst};
        if (probe_.is_passing())
            count_step_();
        else
            take_turn_(kBarrier);
        ::fixy::FixedList<ThreadIndex, kThreads> others{};
        for (ThreadIndex const thread : threads_.indices()) {
            // The thread 0 only starts the others and waits for their end.
            if (thread.raw() != 0 && thread != current_ && threads_.at(thread).state != State::absent)
                keep(others, thread);
        }
        if (!memory_.has_seq_cst_room(others.size() + 2)) fail("an execution has too many seq_cst operations");
        memory_.barrier(current_, others);
        if (is_traced_)
            trace_.append(Step{.what = "barrier", .site = site, .thread = current_, .order = Order::seq_cst});
        settle_(kBarrier, false);
    }

    // The turn of a spin (the end of a wait in test/model/Runtime.h).
    void pause(Site site) noexcept {
        Thread thread = threads_.at(current_);
        // The next pause of a back-off, after the first one ended.
        if (thread.loaded == 0 && !thread.has_stored) {
            ++empty_pauses_;
            if (empty_pauses_ == kEmptyPauses) fail("a spin has pauses and no load");
            return;
        }
        empty_pauses_ = 0;
        if (is_traced_) trace_.append(Step{.what = "pause", .site = site, .thread = current_});
        count_step_();
        probe_.end_turn(current_);
        if (probe_.is_passing()) {
            if (!probe_.pass_turn()) stop_repeat_();
        } else if (!take_idle_pause_(site) && !probe_.stop_at(site, search_)) {
            thread.state = State::paused;
            // A turn that stored is a step of the program, so it stays.
            thread.can_resume = thread.has_stored;
            threads_.set(current_, thread);
            pass_turn_();
            thread = threads_.at(current_);
        }
        thread.loaded = 0;
        thread.has_stored = false;
        threads_.set(current_, thread);
    }

    // Sleeps while the word at cell holds expected.  The kernel queues the thread
    // before it reads the word, and a wake looks at the queue after the store of
    // its caller.  So the read is not behind the view of the last wake.
    [[nodiscard]] SleepEnd sleep(Address cell, std::uint32_t expected, bool has_deadline, Site site) noexcept {
        Operation const operation = arrive_(cell, WordSize::four, Kind::sleep, Order::relaxed, site);
        MessageIndex const woken_at = cells_.at(operation.location).woken_at;
        MessageList found{};
        for (MessageIndex const message : memory_.readable(current_, operation.location, Order::relaxed)) {
            keep(found, message);
            if (message == woken_at) break;
        }
        MessageIndex const message = pick_message_(found);
        memory_.see(current_, operation.location, message);
        note_("futex wait", site, operation, message);
        settle_(operation, false);
        if (memory_.value_of(message) != expected) return SleepEnd::word_changed;
        Thread thread = threads_.at(current_);
        thread.state = State::sleeping;
        thread.has_deadline = has_deadline;
        thread.next = Operation{.kind = Kind::sleep_end, .location = operation.location};
        thread.sleep_end = SleepEnd::woken;
        threads_.set(current_, thread);
        pass_turn_();
        return threads_.at(current_).sleep_end;
    }

    // Wakes at most count sleepers of the word at cell, and gives their count.
    [[nodiscard]] std::uint32_t wake(Address cell, std::uint32_t count, Site site) noexcept {
        Operation const operation = arrive_(cell, WordSize::four, Kind::wake, Order::relaxed, site);
        MessageIndex const seen = memory_.seen_by(current_, operation.location);
        MessageIndex const woken_at = cells_.at(operation.location).woken_at;
        for (MessageIndex const message : memory_.all(operation.location)) {
            if (message == woken_at) break;
            if (message == seen) {
                cells_.set_woken_at(operation.location, seen);
                break;
            }
        }
        std::uint32_t woken = 0;
        for (; woken < count; ++woken) {
            ::fixy::FixedList<ThreadIndex, kThreads> sleepers{};
            for (ThreadIndex const thread : threads_.indices()) {
                Thread const found = threads_.at(thread);
                if (found.state == State::sleeping && found.next.location == operation.location) keep(sleepers, thread);
            }
            if (sleepers.size() == 0) break;
            set_state_(pick_(sleepers), State::running);
        }
        note_("futex wake", site, operation, seen);
        settle_(operation, false);
        return woken;
    }

private:
    enum class State : std::uint8_t {
        absent,
        // The thread goes on to its next operation.
        running,
        // The thread waits for the turn of its next operation.
        ready,
        // The thread waits in a pause of a spin.
        paused,
        // The thread sleeps on a futex word.
        sleeping,
        // The thread waits for the end of the started threads.
        joining,
        ended,
    };

    struct Thread final {
        // The BodyRef of the thread.  It is an address, because an object of static storage
        // holds no reference to a local one.
        Address body{std::uint64_t{0}};
        // One bit for each location that the thread loaded since its last pause.
        std::uint64_t loaded = 0;
        Operation next{};
        // The count of the messages when the search covered the next operation, and
        // the first message that the operation can read.
        std::uint32_t covered_messages = 0;
        std::uint32_t first_message = 0;
        std::uint32_t interrupted_waits = 0;
        std::uint32_t weak_failures = 0;
        SleepEnd sleep_end = SleepEnd::woken;
        State state = State::absent;
        bool is_covered = false;
        bool has_deadline = false;
        // The thread stored a value since its last pause.
        bool has_stored = false;
        // The pause ends when a cell that the thread loaded has a new message.
        bool can_resume = false;
    };

    // A message that a compare-and-swap can read, and what the operation then does.
    struct Outcome final {
        MessageIndex message = ::fixy::index<0>();
        bool has_stored = false;
    };

    // The pauses that end with no message in one execution, before the spin counts
    // as one with no end.
    static constexpr std::uint32_t kStuckPauses = 256;
    // The pauses in a row with no load between them, before the spin counts as one with
    // no end.
    static constexpr std::uint32_t kEmptyPauses = 1000000;
    // The operations of one execution.
    static constexpr std::uint64_t kSteps = 20000;

    [[nodiscard]] static ThreadIndex index_of_(std::size_t raw) noexcept {
        return ThreadIndex::check(raw).expect("a body starts at most kStartedThreads threads");
    }
    [[nodiscard]] static std::uint64_t bit_of_(LocationIndex location) noexcept {
        static_assert(kLocations <= 64, "the set of the loaded locations is one word");
        return std::uint64_t{1} << location.raw();
    }
    // True for a pause of the current thread at site that goes on at once.  Each place has a
    // count of its own, so a spin that waits for its time takes no pause from the next loop.
    [[nodiscard]] bool take_idle_pause_(Site site) noexcept {
        if (limits_.idle_pauses == 0) return false;
        IdlePlaces places = idle_places_.at(current_);
        for (auto const index : places.indices()) {
            IdlePlace const place = places.at(index);
            if (place.pauses != 0 && place.site != site) continue;
            if (place.pauses == limits_.idle_pauses) return false;
            places.set(index, IdlePlace{.site = site, .pauses = place.pauses + 1});
            idle_places_.set(current_, places);
            return true;
        }
        fail("a thread pauses at too many places");
    }
    void set_state_(ThreadIndex index, State state) noexcept {
        Thread thread = threads_.at(index);
        thread.state = state;
        threads_.set(index, thread);
    }

    // The search.

    void prepare_(Limits limits) noexcept {
        limits_ = limits;
        step_count_ = 0;
        fibers_.prepare();
        saved_.save(fibers_);
    }

    // The next execution runs choices, and it probes the pause with the number pause.
    void aim_(::fixy::TextView choices, std::uint32_t pause) noexcept {
        search_ = Search{};
        if (!search_.take(choices)) ::fixy::fatal("the replay text of a model test holds no list of choices");
        probe_.aim(pause);
    }
    // The failure of the last execution.
    [[nodiscard]] ::fixy::Option<Failure> failure_() const noexcept {
        if (!has_failed_) return ::fixy::none;
        return ::fixy::some(
            Failure{.reason = reason_, .choices = text_of_probe(search_.text(), probe_.probed_pause())});
    }

    void run_(BodyRef const& body) noexcept {
        saved_.restore();
        search_.restart();
        probe_.start_execution();
        memory_.reset();
        races_.reset();
        storage_.reset();
        trace_.clear();
        cells_.clear();
        started_ = 0;
        stuck_pauses_ = 0;
        empty_pauses_ = 0;
        preemptions_ = 0;
        places_ = 0;
        stepped_ = ::fixy::index<0>();
        last_step_ = step_count_ + kSteps;
        has_failed_ = false;
        is_repeat_ = false;
        for (ThreadIndex const thread : threads_.indices())
            set_state_(thread, State::absent);
        current_ = ::fixy::index<0>();
        start_fiber_(current_, body);
        is_running_ = true;
        fibers_.enter(current_);
    }
    void start_fiber_(ThreadIndex thread, BodyRef const& body) noexcept {
        threads_.set(thread, Thread{.body = address_of_object(body), .state = State::running});
        hooks_.set(thread, ::fixy::Option<ExitHook>{});
        idle_places_.set(thread, IdlePlaces{});
        fibers_.start(thread);
    }
    [[nodiscard]] ::fixy::Option<ExitHook> take_hook_() noexcept {
        ::fixy::Option<ExitHook> const own = hooks_.at(current_);
        hooks_.set(current_, ::fixy::Option<ExitHook>{});
        return own;
    }

    [[noreturn]] void end_execution_() noexcept {
        is_running_ = false;
        fibers_.leave();
    }
    // Ends an execution that is a part of one that ran before.
    [[noreturn]] void stop_repeat_() noexcept {
        is_repeat_ = true;
        end_execution_();
    }

    // The number below count that the search chooses.
    [[nodiscard]] std::uint32_t choose_(std::size_t count) noexcept {
        for (std::uint32_t const choice : search_.choose(::fixy::saturating_narrow<std::uint32_t>(count)))
            return choice;
        fail_with_no_choice_();
    }
    [[noreturn]] void fail_with_no_choice_() noexcept {
        fail("the execution has too many choices, or the replay text is from a different program");
    }
    // The entry of list that the search chooses.  A list is empty only for a
    // covered operation that has no young message to read.
    template <class Entry, std::size_t Count>
    [[nodiscard]] Entry pick_(::fixy::FixedList<Entry, Count> const& list) noexcept {
        if (list.size() == 0) stop_repeat_();
        // The last message of a list is the one that the thread knows.
        std::size_t const choice = probe_.is_passing() ? list.size() - 1 : choose_(list.size());
        return *list.view().get(choice).expect("a choice of the list");
    }

    // The message that the thread reads: a young one of messages.
    [[nodiscard]] MessageIndex pick_message_(MessageList const& messages) noexcept {
        if (threads_.at(current_).first_message == 0) return pick_(messages);
        MessageList young{};
        for (MessageIndex const message : messages) {
            if (is_young_(message)) keep(young, message);
        }
        return pick_(young);
    }
    [[nodiscard]] bool is_young_(MessageIndex message) const noexcept {
        return message.raw() >= threads_.at(current_).first_message;
    }

    // The turns.

    void count_step_() noexcept {
        ++step_count_;
        if (step_count_ == last_step_) fail("an execution has too many steps, such as those of a spin with no pause");
    }
    // The spin of the probe ended with no new message (test/model/SpinProbe.h).
    [[noreturn]] void fail_counted_spin_() noexcept {
        ReasonText text{};
        static_cast<void>(
            ::fixy::format(text, "a spin ends after {} pauses with no new message, so idle_pauses must be {} or more",
                           probe_.passed(), limits_.idle_pauses + probe_.passed())
                .expect("the text has room"));
        fail_with(text);
    }

    void require_room_(Order order) noexcept {
        if (order == Order::seq_cst && memory_.is_seq_cst_full()) fail("an execution has too many seq_cst operations");
    }

    // The point before an operation: the thread waits until the search chooses it.
    void take_turn_(Operation const& operation) noexcept {
        count_step_();
        require_room_(operation.order);
        Thread thread = threads_.at(current_);
        thread.next = operation;
        thread.state = State::ready;
        threads_.set(current_, thread);
        pass_turn_();
    }

    // Operation of the thread that runs ended, and has_stored says that it gave
    // its cell a message.
    void settle_(Operation const& operation, bool has_stored) noexcept {
        Thread own = threads_.at(current_);
        own.first_message = 0;
        own.has_stored = own.has_stored || has_stored;
        threads_.set(current_, own);
        if (has_stored) stuck_pauses_ = 0;
        for (ThreadIndex const thread : threads_.indices()) {
            Thread other = threads_.at(thread);
            if (other.state != State::ready && other.state != State::sleeping) continue;
            bool const has_message = has_stored && reads(other.next.kind) && other.next.location == operation.location;
            if (has_conflict(operation, other.next)) {
                other.is_covered = false;
                other.first_message = 0;
            } else if (has_message && other.is_covered) {
                other.is_covered = false;
                other.first_message = other.covered_messages;
            } else {
                continue;
            }
            threads_.set(thread, other);
        }
    }

    // The thread that runs waits or ended.  Goes to the thread of the next step,
    // and comes back when the search chooses this one again.
    void pass_turn_() noexcept {
        Thread own = threads_.at(current_);
        own.is_covered = false;
        own.first_message = 0;
        threads_.set(current_, own);
        ThreadIndex const next = next_thread_();
        ThreadIndex const from = current_;
        set_state_(next, State::running);
        current_ = next;
        if (next != from) fibers_.go(from, next);
    }

    [[nodiscard]] ThreadIndex next_thread_() noexcept {
        // A thread that runs goes on up to its next operation.  That is no choice,
        // because the plain accesses before it are in no race.
        for (ThreadIndex const thread : threads_.indices()) {
            Thread const found = threads_.at(thread);
            if (found.state == State::running
                || (found.state == State::paused && found.can_resume && has_news_(thread)))
                return thread;
        }
        ::fixy::FixedList<ThreadIndex, kThreads> ready{};
        bool has_covered = false;
        for (ThreadIndex const thread : threads_.indices()) {
            if (!can_step_(threads_.at(thread))) continue;
            if (threads_.at(thread).is_covered)
                has_covered = true;
            else
                keep(ready, thread);
        }
        if (ready.size() == 0) {
            if (has_covered) stop_repeat_();
            return next_waiting_thread_();
        }
        // The thread of the last step can go on, so each other thread preempts it.
        bool const can_go_on = threads_.at(stepped_).state == State::ready;
        if (can_go_on && preemptions_ == limits_.preemptions) return stepped_;
        if (can_go_on && ready.size() != 1 && !is_place_of_part_()) {
            keep_turn_(ready.view());
            return stepped_;
        }
        std::uint32_t const choice = choose_(ready.size());
        cover_(ready.view().prefix_up_to(choice));
        ThreadIndex const next = *ready.view().get(choice).expect("a choice of the list");
        if (can_go_on && next != stepped_) ++preemptions_;
        stepped_ = next;
        if (threads_.at(next).state == State::sleeping) end_sleep_(next);
        return next;
    }

    // True when the part of the search takes a first preemption at this place (SearchPart of
    // Runtime.h).  The places behind the first preemption belong to each part.
    [[nodiscard]] bool is_place_of_part_() noexcept {
        if (limits_.part.is_whole() || preemptions_ != 0) return true;
        return places_++ % limits_.part.count == limits_.part.index;
    }
    // The thread of the last step goes on, and the text of the choices names it.  A search with a
    // bound covers no thread, so that thread is one of ready.
    void keep_turn_(::fixy::View<ThreadIndex const> ready) noexcept {
        std::uint32_t choice = 0;
        for (ThreadIndex const thread : ready) {
            if (thread == stepped_) break;
            ++choice;
        }
        if (choice == ready.size() || !search_.keep(choice)) fail_with_no_choice_();
    }

    // The search took each of threads at this point before.
    void cover_(::fixy::View<ThreadIndex const> threads) noexcept {
        // The equal execution that ran before can have more preemptions than the bound, and
        // then it did not run.  So a search with a bound takes each order.
        if (!limits_.is_reduced || limits_.preemptions != Limits::kNoBound) return;
        for (ThreadIndex const index : threads) {
            Thread thread = threads_.at(index);
            thread.is_covered = true;
            thread.covered_messages = memory_.message_count();
            threads_.set(index, thread);
        }
    }

    [[nodiscard]] bool can_step_(Thread const& thread) const noexcept {
        if (thread.state == State::sleeping)
            return (thread.has_deadline && !limits_.has_far_deadlines)
                || thread.interrupted_waits < limits_.interrupted_waits;
        return thread.state == State::ready;
    }

    // The sleep of the thread at index ends with no wake.
    void end_sleep_(ThreadIndex index) noexcept {
        Thread thread = threads_.at(index);
        bool const can_interrupt = thread.interrupted_waits < limits_.interrupted_waits;
        bool const can_pass = thread.has_deadline && !limits_.has_far_deadlines;
        bool const is_interrupt = can_interrupt && (!can_pass || choose_(2) == 1);
        if (is_interrupt) ++thread.interrupted_waits;
        thread.sleep_end = is_interrupt ? SleepEnd::interrupted : SleepEnd::deadline_passed;
        thread.state = State::running;
        threads_.set(index, thread);
        settle_(thread.next, false);
    }

    // No operation can run.  The thread that waits for the end of the others goes
    // on after that end.  Else a spin gets one more turn, because it can have a last
    // one.  Each other thread in a pause then waits for a message, because no
    // execution before had the steps that come after that turn.
    [[nodiscard]] ThreadIndex next_waiting_thread_() noexcept {
        ::fixy::Option<ThreadIndex> spin{};
        bool has_ended = true;
        for (std::size_t raw = 0; raw <= started_; ++raw) {
            ThreadIndex const index = index_of_(raw);
            Thread thread = threads_.at(index);
            has_ended = has_ended && (raw == 0 || thread.state == State::ended);
            if (thread.state != State::paused) continue;
            // The spin read an old message, and a different execution reads the
            // news in its place.
            if (has_news_(index)) stop_repeat_();
            thread.can_resume = true;
            threads_.set(index, thread);
            spin = ::fixy::some(ThreadIndex{index});
        }
        if (has_ended && threads_.at(::fixy::index<0>()).state == State::joining) return ::fixy::index<0>();
        for (ThreadIndex const thread : spin) {
            if (stuck_pauses_ == kStuckPauses) fail("a spin waits for a store that no thread does");
            ++stuck_pauses_;
            return thread;
        }
        ::fixy::FixedList<ThreadIndex, kThreads> late{};
        for (ThreadIndex const thread : threads_.indices()) {
            Thread const found = threads_.at(thread);
            if (found.state == State::sleeping && found.has_deadline) keep(late, thread);
        }
        if (late.size() == 0) fail("no thread can take a step: a deadlock or a lost wake");
        ThreadIndex const next = pick_(late);
        stepped_ = next;
        end_sleep_(next);
        return next;
    }

    [[nodiscard]] bool has_news_(ThreadIndex thread) const noexcept {
        std::uint64_t const loaded = threads_.at(thread).loaded;
        for (LocationIndex const location : ::fixy::IndexRange<kLocations>{})
            if ((loaded & bit_of_(location)) != 0 && memory_.has_news(thread, location)) return true;
        return false;
    }

    // The cells.

    // Waits for the turn of an operation on cell.
    [[nodiscard]] Operation arrive_(Address cell, WordSize size, Kind kind, Order order, Site site) noexcept {
        Operation const operation{.kind = kind, .order = order, .location = location_of_(cell, size)};
        if (probe_.probed_pause() != 0) {
            bool const is_of_spin = probe_.take_step(current_, operation, site);
            if (probe_.is_passing() && !is_of_spin) fail_counted_spin_();
            // A loop that also sleeps is no spin.
            if (probe_.is_passing() && kind == Kind::sleep) stop_repeat_();
        }
        if (probe_.is_passing())
            count_step_();
        else
            take_turn_(operation);
        bool const is_read = kind != Kind::store && kind != Kind::change;
        record_(cell, bytes_of(size), is_read ? Access::atomic_read : Access::atomic_write, site);
        return operation;
    }

    // The location of the cell at address.  The word in memory is the first message of
    // a cell that the execution did not use before.
    [[nodiscard]] LocationIndex location_of_(Address address, WordSize size) noexcept {
        for (AtomicCell const cell : cells_.find(address)) {
            if (cell.size != size) fail("the atomic operations of one cell have two sizes");
            return cell.location;
        }
        for (LocationIndex const location : memory_.add_location(read_word(address, size))) {
            cells_.add(AtomicCell{
                .address = address, .location = location, .woken_at = memory_.newest(location), .size = size});
            return location;
        }
        fail("an execution has too many atomic cells");
    }

    void write_newest_(LocationIndex location) noexcept {
        AtomicCell const cell = cells_.at(location);
        write_word(cell.address, cell.size, memory_.value_of(memory_.newest(location)));
    }

    void exchange_(Operation const& operation, MessageIndex message, std::uint64_t value, Order order) noexcept {
        if (!memory_.exchange(current_, operation.location, message, value, order))
            fail("an execution has too many stores");
        write_newest_(operation.location);
        note_loaded_(operation.location);
        settle_(operation, true);
    }

    void note_loaded_(LocationIndex location) noexcept {
        Thread thread = threads_.at(current_);
        thread.loaded |= bit_of_(location);
        threads_.set(current_, thread);
    }

    // The races and the trace.

    [[nodiscard]] static ::fixy::TextView name_of_(Access access) noexcept {
        switch (access) {
            case Access::plain_read:
                return "a plain read";
            case Access::plain_write:
                return "a plain write";
            case Access::atomic_read:
                return "an atomic read";
            case Access::atomic_write:
            default:
                return "an atomic write";
        }
    }

    void record_(Address address, std::size_t size, Access access, Site site) noexcept {
        if (storage_.holds(address) && storage_.state_of(address, size) != BlockState::live) {
            note_access_(name_of_(access), site);
            if (storage_.state_of(address, size) == BlockState::released) fail("an access to a block after its free");
            fail("an access outside each block of the heap");
        }
        for (Race const race : races_.record(address, size, access, current_, memory_.clock_of(current_)))
            fail_race_(name_of_(access), size, race, site);
    }
    [[noreturn]] void fail_race_(::fixy::TextView access, std::size_t size, Race race, Site site) noexcept {
        note_access_(access, site);
        ReasonText text{};
        static_cast<void>(::fixy::format(text, "a data race: {} of {} bytes by thread {} after {} by thread {}", access,
                                         size, current_.raw(), name_of_(race.earlier), race.thread.raw())
                              .expect("the text has room"));
        fail_with(text);
    }
    void note_access_(::fixy::TextView what, Site site) noexcept {
        if (is_traced_) trace_.append(Step{.what = what, .site = site, .thread = current_});
    }

    // Keeps the step of operation for a report.  message is the one that the
    // operation read, or stored.
    void note_(::fixy::TextView what, Site site, Operation const& operation, MessageIndex message) noexcept {
        if (!is_traced_) return;
        trace_.append(Step{.what = what,
                           .site = site,
                           .value = memory_.value_of(message),
                           .newest = memory_.value_of(memory_.newest(operation.location)),
                           .cell = ::fixy::saturating_narrow<std::uint32_t>(operation.location.raw()),
                           .thread = current_,
                           .order = operation.order});
    }

    Search search_{};
    SpinProbe probe_{};
    Memory memory_{};
    Races races_{};
    Trace trace_{};
    Storage storage_{};
    AtomicCells cells_{};
    Fibers fibers_{};
    SavedMemory saved_{};
    ::fixy::FixedArray<Thread, kThreads> threads_{};
    ::fixy::FixedArray<::fixy::Option<ExitHook>, kThreads> hooks_{};
    ::fixy::FixedArray<IdlePlaces, kThreads> idle_places_{};
    std::size_t started_ = 0;
    // The steps of the search, and the count that ends the execution.
    std::uint64_t step_count_ = 0;
    std::uint64_t last_step_ = 0;
    ReasonText reason_{};
    Limits limits_{};
    std::uint32_t stuck_pauses_ = 0;
    std::uint32_t empty_pauses_ = 0;
    // The preemptions of the execution, and the thread of its last step.
    std::uint32_t preemptions_ = 0;
    // The places for a first preemption that the execution had (SearchPart of Runtime.h).
    std::uint32_t places_ = 0;
    ThreadIndex stepped_ = ::fixy::index<0>();
    ThreadIndex current_ = ::fixy::index<0>();
    bool is_running_ = false;
    bool has_failed_ = false;
    bool is_repeat_ = false;
    bool is_traced_ = false;
};

}  // namespace crucible::test::model
