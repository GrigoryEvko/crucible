#pragma once

// The order of the seq_cst operations of one execution.
//
// C++20 gives the seq_cst operations and fences one total order.  The coherence
// order of a cell puts two of them in order.  In that order a load stands after the
// message that it reads and before the next one.  When A stands before B in it,
// this order must hold:
//
//   A, B                                 for two seq_cst accesses
//   A, each fence that B happens before  for a seq_cst access A
//   each fence that happens before A, B  for a seq_cst access B
//   each fence that happens before A, each fence that B happens before
//
// An operation that happens before a second one also comes first.  An execution is
// one of C++20 when these pairs have no cycle.  permits() answers before the access
// runs, so the search takes no message and no place that makes a cycle.
//
// The order is not the order in which the search runs the operations.  A relaxed
// store after a seq_cst store can be visible before it, so a relaxed load that
// reads the second store says nothing about the first one.
//
// Difference from C++20
//   C++20 uses a smaller relation than happens-before for two operations of two
//   threads, so that Power needs no more fences.  This class uses happens-before
//   itself.  On x86-64 and aarch64 a store becomes visible to all other cores at one
//   time, so each execution of the hardware has such an order.

#include "Knowledge.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// The place of an access in the coherence order of its cell.
struct Rank final {
    std::uint32_t raw = 0;

    [[nodiscard]] static constexpr Rank of_message(std::uint32_t position) noexcept { return Rank{3 * position + 1}; }
    [[nodiscard]] static constexpr Rank of_read(std::uint32_t position) noexcept { return Rank{3 * position + 2}; }
    // A message that is to go to position, before the one that stands there.
    [[nodiscard]] static constexpr Rank before(std::uint32_t position) noexcept { return Rank{3 * position}; }

    [[nodiscard]] friend constexpr bool operator<(Rank left, Rank right) noexcept { return left.raw < right.raw; }
};

class SeqCst final {
public:
    void reset() noexcept { count_ = 0; }
    // True when the execution has no room for one more seq_cst operation.
    [[nodiscard]] bool is_full() const noexcept { return count_ == kEvents; }

    // True when an access with rank at location keeps the order.  clock is what
    // happens before the access.  Complexity: linear in the seq_cst operations, and
    // cubic in them when one of them knows a later message.
    [[nodiscard]] bool permits(Positions const& positions, LocationIndex location, Rank rank, Clock const& clock,
                               bool is_seq_cst) const noexcept {
        Mask const later = later_of_(positions, location, rank);
        if (later == 0) return true;
        Reached reached{};
        for (EventIndex const event : events_.indices()) {
            if (event.raw() >= count_) break;
            Mask next = events_.at(event).next;
            if (events_.at(event).is_fence != 0 && happens_before_(event, clock)) next |= later;
            if (is_seq_cst && is_before_(positions, event, location, rank, clock)) next |= Mask{1} << count_;
            reached.set(event, next);
        }
        if (is_seq_cst) reached.set(ReachedIndex::check(count_).expect("a place for the access"), later);
        return !has_cycle_(reached);
    }

    // An access of thread to message of location ran.  is_read says that it stored
    // nothing.
    void add_access(Positions const& positions, ThreadIndex thread, LocationIndex location, MessageIndex message,
                    bool is_read, Clock const& clock, bool is_seq_cst) noexcept {
        if (count_ == 0 && !is_seq_cst) return;
        std::uint16_t const access = access_of_(message, is_read);
        Rank const rank = rank_of_(positions, access);
        Mask const later = later_of_(positions, location, rank);
        for (EventIndex const event : events_.indices()) {
            if (event.raw() >= count_) break;
            Event changed = events_.at(event);
            if (changed.is_fence != 0 && happens_before_(event, clock)) {
                changed.next |= later;
                std::uint16_t const first = first_after_.at(place_of_(event, location));
                if (first == 0 || rank < rank_of_(positions, first))
                    first_after_.set(place_of_(event, location), access);
            }
            if (is_seq_cst && is_before_(positions, event, location, rank, clock)) changed.next |= Mask{1} << count_;
            events_.set(event, changed);
        }
        if (!is_seq_cst) return;
        EventIndex const own = add_(thread, clock, later, false);
        last_before_.set(place_of_(own, location), access);
        first_after_.set(place_of_(own, location), access);
    }

    // A fence of thread ran.  known is what the thread knows of the first locations.
    void add_fence(Positions const& positions, ThreadIndex thread, Knowledge const& known,
                   std::size_t locations) noexcept {
        // An event that only happens before the fence gets no pair here.  Each cycle has
        // a pair of the coherence order.  When such a pair leads to that event, the
        // fence knows the same access, so the pair also leads to the fence.
        for (EventIndex const event : events_.indices()) {
            if (event.raw() >= count_) break;
            bool is_before = false;
            for (LocationIndex const location : known.view.newest.indices()) {
                if (is_before || location.raw() >= locations) break;
                std::uint16_t const first = first_after_.at(place_of_(event, location));
                is_before = first != 0 && rank_of_(positions, first) < rank_of_(positions, last_of_(known, location));
            }
            Event changed = events_.at(event);
            if (is_before) changed.next |= Mask{1} << count_;
            events_.set(event, changed);
        }
        EventIndex const own = add_(thread, known.clock, 0, true);
        for (LocationIndex const location : known.view.newest.indices()) {
            if (location.raw() >= locations) break;
            last_before_.set(place_of_(own, location), last_of_(known, location));
        }
    }

    // The count of the operations, and room for more of them.
    [[nodiscard]] std::size_t count() const noexcept { return count_; }
    [[nodiscard]] bool has_room(std::size_t more) const noexcept { return count_ + more <= kEvents; }

    // The operation with the number earlier comes before the one with the number later, also
    // when neither one happens before the other (the barrier of test/model/Memory.h).
    void put_before(std::size_t earlier, std::size_t later) noexcept {
        EventIndex const index = EventIndex::check(earlier).expect("an operation of the execution");
        Event changed = events_.at(index);
        changed.next |= Mask{1} << later;
        events_.set(index, changed);
    }

private:
    static constexpr std::size_t kEvents = 32;
    using Mask = std::uint64_t;
    using EventIndex = ::fixy::Index<kEvents>;
    using PlaceIndex = ::fixy::Index<kEvents * kLocations>;
    using ReachedIndex = ::fixy::Index<kEvents + 1>;
    // For each event, and for the access that permits() asks for, the events that
    // must come later.
    using Reached = ::fixy::FixedArray<Mask, kEvents + 1>;

    struct Event final {
        // The events that must come later, one bit for each.
        Mask next = 0;
        // The thread of the event, and the count of its operations at that time.
        std::uint32_t thread = 0;
        std::uint32_t thread_count = 0;
        std::uint32_t is_fence = 0;
        std::uint32_t pad_after_fence = 0;
    };

    // An access as a number that is not zero: its message, and one bit for a load.
    [[nodiscard]] static std::uint16_t access_of_(std::size_t message, bool is_read) noexcept {
        return ::fixy::saturating_narrow<std::uint16_t>(2 * (message + 1) + (is_read ? 1 : 0));
    }
    [[nodiscard]] static std::uint16_t access_of_(MessageIndex message, bool is_read) noexcept {
        return access_of_(message.raw(), is_read);
    }
    // Each access up to the last message that known holds, with the loads of it.  A
    // view that stands for the first message of a location can hold a zero.  The
    // message 0 also is a first message, so its position is the same.
    [[nodiscard]] static std::uint16_t last_of_(Knowledge const& known, LocationIndex location) noexcept {
        return access_of_(std::size_t{known.view.newest.at(location)}, true);
    }
    [[nodiscard]] static Rank rank_of_(Positions const& positions, std::uint16_t access) noexcept {
        std::uint32_t const position =
            positions.at(MessageIndex::check(access / 2U - 1U).expect("an access names a message"));
        return access % 2 == 0 ? Rank::of_message(position) : Rank::of_read(position);
    }
    [[nodiscard]] static PlaceIndex place_of_(EventIndex event, LocationIndex location) noexcept {
        return PlaceIndex::check(::fixy::strict_add(event.raw() * kLocations, location.raw()))
            .expect("a place of the table");
    }

    // True when event happens before an operation with clock.
    [[nodiscard]] bool happens_before_(EventIndex event, Clock const& clock) const noexcept {
        Event const& found = events_.at(event);
        return found.thread_count <= clock.counts.at(ThreadIndex::check(found.thread).expect("the thread of an event"));
    }

    // The events that must come after an access with rank at location.
    [[nodiscard]] Mask later_of_(Positions const& positions, LocationIndex location, Rank rank) const noexcept {
        Mask later = 0;
        for (EventIndex const event : events_.indices()) {
            if (event.raw() >= count_) break;
            std::uint16_t const last = last_before_.at(place_of_(event, location));
            if (last != 0 && rank < rank_of_(positions, last)) later |= Mask{1} << event.raw();
        }
        return later;
    }
    // True when event must come before a seq_cst access with rank at location.
    [[nodiscard]] bool is_before_(Positions const& positions, EventIndex event, LocationIndex location, Rank rank,
                                  Clock const& clock) const noexcept {
        std::uint16_t const first = first_after_.at(place_of_(event, location));
        return happens_before_(event, clock) || (first != 0 && rank_of_(positions, first) < rank);
    }

    [[nodiscard]] EventIndex add_(ThreadIndex thread, Clock const& clock, Mask next, bool is_fence) noexcept {
        EventIndex const own = EventIndex::check(count_).expect("the caller asks is_full first");
        ++count_;
        events_.set(own, Event{.next = next,
                               .thread = ::fixy::saturating_narrow<std::uint32_t>(thread.raw()),
                               .thread_count = clock.counts.at(thread),
                               .is_fence = is_fence ? 1U : 0U});
        for (LocationIndex const location : ::fixy::IndexRange<kLocations>{}) {
            last_before_.set(place_of_(own, location), 0);
            first_after_.set(place_of_(own, location), 0);
        }
        return own;
    }

    // True when an event reaches itself.
    [[nodiscard]] static bool has_cycle_(Reached& reached) noexcept {
        for (ReachedIndex const middle : reached.indices()) {
            Mask const onward = reached.at(middle);
            if (onward == 0) continue;
            for (ReachedIndex const event : reached.indices()) {
                if ((reached.at(event) >> middle.raw() & 1U) != 0) reached.set(event, reached.at(event) | onward);
            }
        }
        for (ReachedIndex const event : reached.indices()) {
            if ((reached.at(event) >> event.raw() & 1U) != 0) return true;
        }
        return false;
    }

    ::fixy::FixedArray<Event, kEvents> events_{};
    // For each event and each location: the last access that is the event or happens
    // before it, and the first access that is the event or that it happens before.
    // A zero is no access.
    ::fixy::FixedArray<std::uint16_t, kEvents * kLocations> last_before_{};
    ::fixy::FixedArray<std::uint16_t, kEvents * kLocations> first_after_{};
    std::size_t count_ = 0;
};

}  // namespace crucible::test::model
