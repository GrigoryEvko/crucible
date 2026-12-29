#pragma once

// The memory model of the model checker: which stores a load can read, where a
// store can go, and what each operation teaches its thread.
//
// The model is the one of C++20 with no load buffering.  It holds, for each
// location, the messages of its stores in modification order.  A thread has a view:
// for each location, the newest message that it can no longer read behind.  A load
// picks a message at its view or after it, so a load can read an old value, and the
// search tries each one.
//
//   now          what the thread knows
//   on_acquire   what an acquire fence would add: the knowledge of each message
//                that a relaxed load read
//   on_release   what a relaxed store passes on: the knowledge at the last
//                release fence
//
// Knowledge is a view and a clock.  The clock counts the operations of each
// thread that happen before, and the check of the data races reads it.
//
// The operations
//   load      the view of the location moves to the message.  An acquire load
//             takes the knowledge of the message
//   store     a message after the view of the thread.  It can stand before a
//             message of a different thread that the thread did not see
//   exchange  a read-modify-write reads one message and stores directly after
//             it.  No later store goes between the two, and the knowledge of the
//             message goes on into the stored one (the release sequence of C++20)
//   fence     an acquire fence takes on_acquire, and a release fence sets
//             on_release
//
// test/model/SeqCst.h refuses each message and each place that would put the
// seq_cst operations into no order.
//
// No load buffering
//   A load reads only a store that the search did before, so two threads cannot
//   each read the later store of the other.  C++ and aarch64 permit that for
//   relaxed operations.  A green test says nothing about an execution with such
//   a cycle, and a cycle needs a relaxed load whose value, from a different
//   thread, goes into a store of another cell.  The relaxed loads of the base:
//     - load_owned of a cell of one writer, load_own of SlotRows, add of
//       ShardedCell, the shares of SharedPoolState.  The thread reads its own
//       last store, so no cycle goes through the load
//     - the claim cell and LendCount.  The thread compares the value and stores
//       it nowhere
//     - the count of the sites of the wait engine.  The thread drops the value
//     - the ticket of MpscRing (head_) and the two tickets of MpmcRing (head_
//       and tail_).  A ticket comes from the relaxed step of a different thread,
//       and publish stores the turn of the ticket into the word of its cell.
//       These two rings are the types whose green test has this limit

#include "Knowledge.h"
#include "SeqCst.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

using MessageList = ::fixy::FixedList<MessageIndex, kPlaces>;
// The places where a store can go: the position that the stored message gets.
using PlaceList = ::fixy::FixedList<std::uint32_t, kPlaces>;

// The memory of one execution.
class Memory final {
public:
    // Starts an execution with no location, and with the thread 0 alone.
    void reset() noexcept {
        location_count_ = 0;
        message_count_ = 0;
        seq_cst_.reset();
        ThreadMemory first{};
        first.now.clock.counts.set(::fixy::index<0>(), 1);
        threads_.set(::fixy::index<0>(), first);
    }

    // A location whose first message has value.  Each thread can read it.  No value
    // when the execution has no room for one more.
    [[nodiscard]] ::fixy::Option<LocationIndex> add_location(std::uint64_t value) noexcept {
        CRUCIBLE_LET_ELSE(location, LocationIndex::check(location_count_), ::fixy::none);
        CRUCIBLE_LET_ELSE(message, MessageIndex::check(message_count_), ::fixy::none);
        ++location_count_;
        ++message_count_;
        messages_.set(message, Message{.value = value});
        positions_.set(message, 0);
        Location fresh{};
        fresh.order.set(::fixy::index<0>(), raw_(message));
        fresh.count = 1;
        locations_.set(location, fresh);
        first_of_.set(location, raw_(message));
        TouchedBy no_thread{};
        no_thread.fill(kNoMessage);
        touched_.set(location, no_thread);
        return ::fixy::some(location);
    }

    // True when the execution has no room for one more seq_cst operation.
    [[nodiscard]] bool is_seq_cst_full() const noexcept { return seq_cst_.is_full(); }

    [[nodiscard]] Clock const& clock_of(ThreadIndex thread) const noexcept { return threads_.at(thread).now.clock; }

    // Starts child with the knowledge of parent.  child did no fence, so a relaxed
    // store of it passes nothing on.  The count of child goes on from the thread
    // that had its index before, whose end parent knows.  child touched no location yet.
    void start_thread(ThreadIndex parent, ThreadIndex child) noexcept {
        threads_.set(child, ThreadMemory{.now = threads_.at(parent).now});
        for (LocationIndex const location : touched_.indices()) {
            if (location.raw() >= location_count_) break;
            set_touched_(child, location, kNoMessage);
        }
        step_(child);
        step_(parent);
    }
    // Gives parent the knowledge of child, which ended.
    void join_thread(ThreadIndex parent, ThreadIndex child) noexcept {
        ThreadMemory memory = threads_.at(parent);
        join_(memory.now, threads_.at(child).now);
        threads_.set(parent, memory);
    }

    [[nodiscard]] std::uint64_t value_of(MessageIndex message) const noexcept { return messages_.at(message).value; }

    // The count of the messages of each location.  The next message gets it as its
    // number, so a younger message has a larger number.
    [[nodiscard]] std::uint32_t message_count() const noexcept { return message_count_; }

    // The newest message in modification order: the bytes that the memory holds.
    [[nodiscard]] MessageIndex newest(LocationIndex location) const noexcept {
        return message_at_(location, locations_.at(location).count - 1);
    }

    // Each message of location, from the newest.
    [[nodiscard]] MessageList all(LocationIndex location) const noexcept {
        MessageList found{};
        for (std::uint32_t place = locations_.at(location).count; place != 0; --place)
            keep(found, message_at_(location, place - 1));
        return found;
    }

    // The messages that a load of thread can read, from the newest.
    [[nodiscard]] MessageList readable(ThreadIndex thread, LocationIndex location, Order order) const noexcept {
        MessageList found{};
        for (std::uint32_t place = locations_.at(location).count; place > bound_(thread, location); --place) {
            MessageIndex const message = message_at_(location, place - 1);
            if (permits_(thread, location, Rank::of_read(place - 1), order, ::fixy::some(message)))
                keep(found, message);
        }
        return found;
    }

    // The messages that a read-modify-write of thread can read, from the newest:
    // each readable message whose successor no other one attached.
    [[nodiscard]] MessageList changeable(ThreadIndex thread, LocationIndex location, Order order) const noexcept {
        MessageList found{};
        for (std::uint32_t place = locations_.at(location).count; place > bound_(thread, location); --place) {
            MessageIndex const message = message_at_(location, place - 1);
            if (!is_attached_(location, place)
                && permits_(thread, location, Rank::before(place), order, ::fixy::some(message)))
                keep(found, message);
        }
        return found;
    }

    // The places of a store of thread, from the end of the modification order.
    [[nodiscard]] PlaceList places(ThreadIndex thread, LocationIndex location, Order order) const noexcept {
        PlaceList found{};
        for (std::uint32_t place = locations_.at(location).count; place > bound_(thread, location); --place) {
            if (!is_attached_(location, place) && permits_(thread, location, Rank::before(place), order, ::fixy::none))
                keep(found, place);
        }
        return found;
    }

    // Thread reads message, one of readable().
    void load(ThreadIndex thread, LocationIndex location, MessageIndex message, Order order) noexcept {
        see(thread, location, message);
        set_touched_(thread, location, raw_(message));
        take_(thread, messages_.at(message).knowledge, order);
        add_access_(thread, location, message, true, order);
        step_(thread);
    }

    // Thread stores value at place, one of places().  False when the execution
    // has no room for one more message.
    [[nodiscard]] bool store(ThreadIndex thread, LocationIndex location, std::uint64_t value, std::uint32_t place,
                             Order order) noexcept {
        return put_(thread, location, value, place, order, ::fixy::none);
    }

    // Thread reads message, one of changeable(), and stores value directly after
    // it.  False when the execution has no room.
    [[nodiscard]] bool exchange(ThreadIndex thread, LocationIndex location, MessageIndex message, std::uint64_t value,
                                Order order) noexcept {
        take_(thread, messages_.at(message).knowledge, order);
        return put_(thread, location, value, positions_.at(message) + 1U, order, ::fixy::some(message));
    }

    void fence(ThreadIndex thread, Order order) noexcept {
        ThreadMemory memory = threads_.at(thread);
        if (acquires(order)) join_(memory.now, memory.on_acquire);
        if (order == Order::seq_cst) seq_cst_.add_fence(positions_, thread, memory.now, location_count_);
        if (releases(order)) memory.on_release = memory.now;
        threads_.set(thread, memory);
        step_(thread);
    }

    // True when the execution has room for more seq_cst operations.
    [[nodiscard]] bool has_seq_cst_room(std::size_t more) const noexcept { return seq_cst_.has_room(more); }

    // The expedited barrier of the process, which caller asks for: a fence of caller, then one of
    // each of the others at the place where it stands, and then a fence of caller.  The kernel
    // makes each other core run a full barrier between the start and the end of the call.
    //
    // The fence of another thread only takes a place in the order of the seq_cst operations.  It
    // gives that thread and the caller no knowledge of each other.  So a program that needs the
    // barrier for the order of its plain data has a data race here, and no answer is too good.
    void barrier(ThreadIndex caller, ::fixy::FixedList<ThreadIndex, kThreads> const& others) noexcept {
        fence(caller, Order::seq_cst);
        std::size_t const first = seq_cst_.count() - 1;
        for (ThreadIndex const other : others) {
            seq_cst_.add_fence(positions_, other, threads_.at(other).now, location_count_);
            step_(other);
            seq_cst_.put_before(first, seq_cst_.count() - 1);
        }
        fence(caller, Order::seq_cst);
        std::size_t const last = seq_cst_.count() - 1;
        for (std::size_t operation = first + 1; operation < last; ++operation)
            seq_cst_.put_before(operation, last);
    }

    // Thread can no longer read location behind message.
    void see(ThreadIndex thread, LocationIndex location, MessageIndex message) noexcept {
        ThreadMemory memory = threads_.at(thread);
        raise_(memory.now.view, location, message);
        threads_.set(thread, memory);
    }

    // The message that the view of thread holds for location.
    [[nodiscard]] MessageIndex seen_by(ThreadIndex thread, LocationIndex location) const noexcept {
        return newest_of_(threads_.at(thread).now.view, location);
    }
    // The last message of location that thread read or stored, or the one of its view when it did
    // neither.  The view can be newer: an acquire of a different location after that load raises
    // it.  The thread did not read the value of the newer message, so its next load gives
    // something new.
    [[nodiscard]] MessageIndex touched_by(ThreadIndex thread, LocationIndex location) const noexcept {
        return MessageIndex::check(touched_.at(location).at(thread)).value_or(seen_by(thread, location));
    }
    // True when location has a message after the last one that thread touched.
    [[nodiscard]] bool has_news(ThreadIndex thread, LocationIndex location) const noexcept {
        return touched_by(thread, location) != newest(location);
    }

private:
    // One store of one location.
    struct Message final {
        std::uint64_t value = 0;
        Knowledge knowledge{};
        // Not zero when a read-modify-write read the message directly before.
        std::uint32_t is_attached = 0;
    };
    struct ThreadMemory final {
        Knowledge now{};
        Knowledge on_acquire{};
        Knowledge on_release{};
    };
    // The message at each position of the modification order of a location.
    struct Location final {
        ::fixy::FixedArray<std::uint16_t, kPlaces> order{};
        std::uint32_t count = 0;
    };

    // For one location, the last message that each thread touched.  No message has the number
    // of a thread that touched none.
    using TouchedBy = ::fixy::FixedArray<std::uint16_t, kThreads>;
    static constexpr std::uint16_t kNoMessage = ::fixy::max_of<std::uint16_t>;
    static_assert(kMessages <= kNoMessage);

    [[nodiscard]] static std::uint16_t raw_(MessageIndex message) noexcept {
        return ::fixy::saturating_narrow<std::uint16_t>(message.raw());
    }
    [[nodiscard]] static MessageIndex index_of_(std::uint32_t raw) noexcept {
        return MessageIndex::check(raw).expect("a message is below kMessages");
    }
    [[nodiscard]] static ::fixy::Index<kPlaces> place_of_(std::uint32_t raw) noexcept {
        return ::fixy::Index<kPlaces>::check(raw).expect("a position is below kPlaces");
    }
    [[nodiscard]] MessageIndex message_at_(LocationIndex location, std::uint32_t position) const noexcept {
        return index_of_(locations_.at(location).order.at(place_of_(position)));
    }
    [[nodiscard]] bool is_attached_(LocationIndex location, std::uint32_t position) const noexcept {
        return position < locations_.at(location).count
            && messages_.at(message_at_(location, position)).is_attached != 0;
    }
    [[nodiscard]] MessageIndex newest_of_(View const& view, LocationIndex location) const noexcept {
        return index_of_(::fixy::max(view.newest.at(location), first_of_.at(location)));
    }

    // Thread read the message with the number raw of location, or stored it.
    void set_touched_(ThreadIndex thread, LocationIndex location, std::uint16_t raw) noexcept {
        TouchedBy of_threads = touched_.at(location);
        of_threads.set(thread, raw);
        touched_.set(location, of_threads);
    }

    // The first position that thread can read, which is also the position before
    // the first place of a store.
    [[nodiscard]] std::uint32_t bound_(ThreadIndex thread, LocationIndex location) const noexcept {
        return positions_.at(newest_of_(threads_.at(thread).now.view, location));
    }

    // True when an access of thread with rank keeps the order of the seq_cst
    // operations.  read is the message of a load, whose knowledge an acquire takes.
    [[nodiscard]] bool permits_(ThreadIndex thread, LocationIndex location, Rank rank, Order order,
                                ::fixy::Option<MessageIndex> read) const noexcept {
        bool const is_seq_cst = order == Order::seq_cst;
        Clock clock = threads_.at(thread).now.clock;
        if (is_seq_cst) {
            for (MessageIndex const message : read)
                clock.join(messages_.at(message).knowledge.clock);
        }
        return seq_cst_.permits(positions_, location, rank, clock, is_seq_cst);
    }
    void add_access_(ThreadIndex thread, LocationIndex location, MessageIndex message, bool is_read,
                     Order order) noexcept {
        seq_cst_.add_access(positions_, thread, location, message, is_read, threads_.at(thread).now.clock,
                            order == Order::seq_cst);
    }

    // Moves view to message, when it is newer than the message of view.
    void raise_(View& view, LocationIndex location, MessageIndex message) const noexcept {
        if (positions_.at(message) > positions_.at(newest_of_(view, location)))
            view.newest.set(location, raw_(message));
    }
    void join_(Knowledge& knowledge, Knowledge const& other) const noexcept {
        for (LocationIndex const location : knowledge.view.newest.indices()) {
            if (location.raw() >= location_count_) break;
            raise_(knowledge.view, location, newest_of_(other.view, location));
        }
        knowledge.clock.join(other.clock);
    }

    // The knowledge of a message that thread reads: at once for an acquire, and
    // for the next acquire fence in each case.
    void take_(ThreadIndex thread, Knowledge const& taken, Order order) noexcept {
        ThreadMemory memory = threads_.at(thread);
        join_(memory.on_acquire, taken);
        if (acquires(order)) join_(memory.now, taken);
        threads_.set(thread, memory);
    }
    // The next operation of thread has a count of its own, so an access after a
    // release does not happen before the acquire of it.
    void step_(ThreadIndex thread) noexcept {
        ThreadMemory memory = threads_.at(thread);
        memory.now.clock.counts.set(thread, memory.now.clock.counts.at(thread) + 1);
        threads_.set(thread, memory);
    }

    // The message at place.  read is the message that a read-modify-write read,
    // whose knowledge goes on into the stored one.
    [[nodiscard]] bool put_(ThreadIndex thread, LocationIndex location, std::uint64_t value, std::uint32_t place,
                            Order order, ::fixy::Option<MessageIndex> read) noexcept {
        Location changed = locations_.at(location);
        CRUCIBLE_LET_ELSE(message, MessageIndex::check(message_count_), false);
        if (changed.count == kPlaces) return false;
        ++message_count_;
        for (std::uint32_t position = changed.count; position > place; --position) {
            std::uint16_t const moved = changed.order.at(place_of_(position - 1));
            changed.order.set(place_of_(position), moved);
            positions_.set(index_of_(moved), position);
        }
        changed.order.set(place_of_(place), raw_(message));
        ++changed.count;
        locations_.set(location, changed);
        positions_.set(message, place);

        see(thread, location, message);
        set_touched_(thread, location, raw_(message));
        Knowledge passed = releases(order) ? threads_.at(thread).now : threads_.at(thread).on_release;
        for (MessageIndex const before : read)
            join_(passed, messages_.at(before).knowledge);
        messages_.set(message, Message{.value = value, .knowledge = passed, .is_attached = read.is_some() ? 1U : 0U});
        add_access_(thread, location, message, false, order);
        step_(thread);
        return true;
    }

    ::fixy::FixedArray<Message, kMessages> messages_{};
    Positions positions_{};
    ::fixy::FixedArray<Location, kLocations> locations_{};
    ::fixy::FixedArray<ThreadMemory, kThreads> threads_{};
    // The last message of each location that each thread read or stored (touched_by).
    ::fixy::FixedArray<TouchedBy, kLocations> touched_{};
    // The first message of each location.
    ::fixy::FixedArray<std::uint16_t, kLocations> first_of_{};
    SeqCst seq_cst_{};
    std::uint32_t location_count_ = 0;
    std::uint32_t message_count_ = 0;
};

}  // namespace crucible::test::model
