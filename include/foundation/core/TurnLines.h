#pragma once

// The lines of one direction of a dialog: two threads that send one message each in turn,
// so at most one message is under way.
//
//   lines.publish(turn, item)     writes the item and its turn into each place of the message
//   lines.own_ahead(turn)         asks for the places of that message, for its stores
//   lines.ask(turn, at)           asks for one look place of the message, for its reader
//   lines.look(turn, at)          the item, when that look place holds the message
//   lines.poll(turn)              the item, when the poll place holds the message
//   lines.poll_after(turn, chain) the same, with a read that starts at the end of a chain
//                                 (foundation/core/WorkChain.h)
//
// Places
//   A look before the message takes the line away from the sender, and the store of the
//   message then waits for one trip more.  So the sender writes a message into one poll
//   place and into some look places, the last look place first.  The reader looks at one
//   place after the other.  An early look costs only its own place.  Two sets of look
//   places take turns, so the sender owns the lines of a message before it writes them.
//
// Turn
//   Each place holds the number of its message modulo 4 (TurnCount).  Two bits are enough.
//   At most one message is under way, so the reader of message n finds in the poll place
//   message n - 1 or n, and in a look place message n - 2 or n.  No two of these three have
//   one turn.  A sender that stops between two of its stores leaves some places at their
//   old message, and the reader takes the item from a place that holds the new one.  The
//   sender writes the places of message n + 1 only after it has read the answer to message
//   n, and it writes each place of message n before that.
//
// Orders
//   In each place the sender writes the item first and then the turn, with a release store.
//   The reader loads the turn first, with an acquire load, and reads the item only when the
//   turn is right.  So no store has to be wider than a word: a reader that sees the turn
//   sees each byte of the item.
//
// Sizes
//   A place has 128 bytes, because a core can fetch the line beside the one that it reads.
//   An item of at most 56 bytes stands in one line with its turn and has 8 look places.  An
//   item of at most 120 bytes takes both lines and has 6.  A larger item has only its poll
//   place, because its copies cost more than a late look.  Measured on an EPYC 9754 inside
//   one L3 group, with 0 to 39 multiplies of work on each side: a trip with items of 120
//   bytes took 240 ns with 6 looks, 278 with 8 or 4 of them, and 293 with a poll.  With items
//   of 248 bytes it took 310 ns with a poll, and 329 with 4 looks.
//   So one direction takes 17 places for a small item: 2176 bytes of addresses, and 1088
//   bytes of the first cache.
//
// Halves
//   A small item leaves one line of each place empty, so the lines of one direction stand in
//   each second set of the first cache.  The two directions of a dialog take different
//   halves, and the dialog then spreads over all sets.  So a cache of 64 sets with 8 lines
//   each holds the 34 lines of 15 dialogs, and with one half for all lines it would hold 7.
//
// The protocol of the dialog hands each item from one thread to the other, so the class
// states handoff_cell{} of foundation/Transfer.h, as RingCells does.

#include <foundation/ByteSeal.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/Ref.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/WorkChain.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The line of each place that holds a small item (the halves).
enum class TurnHalf : std::uint8_t {
    first = 0,
    second = 1,
};

// The number of a message of one direction, modulo 4 (the turn).  The first message has the
// turn 1, because each place starts with the turn 0.
class TurnCount final {
    std::uint64_t value_ = 0;
    // No copy of bytes makes a turn.  The seal has no ==, so the == below is written out.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit TurnCount(std::uint64_t value) noexcept : value_{value} {}

    template <RingCellValue T, TurnHalf Half>
    friend class TurnLines;

public:
    // The turn before the first message.
    constexpr TurnCount() noexcept = default;

    // The turn of the next message.
    [[nodiscard]] constexpr TurnCount next() const noexcept { return TurnCount{(value_ + 1) & 3}; }

    [[nodiscard]] constexpr bool operator==(TurnCount const& other) const noexcept { return value_ == other.value_; }
};

namespace detail {

// The bytes of one place, and of one line of the cache.
inline constexpr std::size_t turn_place_bytes = 128;
inline constexpr std::size_t turn_line_bytes = 64;

// Bytes with no meaning between two members, or no member for a count of zero.
template <std::size_t Count, class Where>
struct TurnPad final {
    FixedArray<std::uint8_t, Count> const bytes{};
};
template <class Where>
struct TurnPad<0, Where> final {};

// One place: the turn, and the item at the first multiple of its alignment after it.  A
// small item with its turn stands in the line that Half names.
template <class T, TurnHalf Half>
struct alignas(turn_place_bytes) TurnPlace {
    static constexpr std::size_t item_offset = alignof(T) > sizeof(std::uint64_t) ? alignof(T) : sizeof(std::uint64_t);
    static constexpr std::size_t lines = (item_offset + sizeof(T) + turn_line_bytes - 1) / turn_line_bytes;
    static constexpr std::size_t lead = lines == 1 && Half == TurnHalf::second ? turn_line_bytes : 0;
    static constexpr std::size_t used = lead + item_offset + sizeof(T);

    [[no_unique_address]] TurnPad<lead, struct BeforeTheTurn> before{};
    Atomic<std::uint64_t> turn{0};
    [[no_unique_address]] TurnPad<item_offset - sizeof(std::uint64_t), struct BeforeTheItem> gap{};
    RingCell<T> item{};
    [[no_unique_address]] TurnPad<(turn_place_bytes - used % turn_place_bytes) % turn_place_bytes, struct AfterTheItem>
        tail{};
};

struct NoLookPlaces final {};

}  // namespace detail

template <RingCellValue T, TurnHalf Half = TurnHalf::first>
class[[= ::foundation::transfer::handoff_cell{}]] TurnLines : ::foundation::Pinned<TurnLines<T, Half>> {
    using Place = detail::TurnPlace<T, Half>;

public:
    using value_type = T;
    // The look places of one message (the sizes).
    static constexpr std::size_t look_count = Place::lines == 1 ? 8 : Place::lines == 2 ? 6 : 0;
    static constexpr bool has_looks = look_count != 0;
    // The index of a look place.  Its count is a power of two, so a WorkChain can hold it.
    using LookIndex = Index<8>;

private:
    using LookPlaces = std::conditional_t<has_looks, Place[2][has_looks ? look_count : 1], detail::NoLookPlaces>;

    [[no_unique_address]] LookPlaces looked_{};
    Place polled_{};

    static_assert(sizeof(Place) % detail::turn_place_bytes == 0);

public:
    TurnLines() noexcept = default;

    // Writes the item and its turn into the poll place, and then into each look place of the
    // message, the last one first (the places).  The stores share the address of the first
    // look place.  With two indexes, a Debug build computes the address of each place anew,
    // and it takes 49 instructions in place of 24.  Complexity: linear in the look places.
    [[gnu::always_inline]] void publish(TurnCount turn, T const& item) noexcept {
        store_(polled_, turn, item);
        if constexpr (has_looks) {
            Place* const first = looked_[turn.value_ & 1];
#pragma GCC unroll 8
            for (std::size_t left = look_count; left != 0; --left)
                store_(first[left - 1], turn, item);
        }
    }

    // Asks for each look place of the message of turn, in the state that lets a store change
    // it.  The hint changes no value.  Complexity: linear in the look places.
    [[gnu::always_inline]] void own_ahead(TurnCount turn) const noexcept {
        if constexpr (has_looks) {
            Place const(&set)[look_count] = looked_[turn.value_ & 1];
#pragma GCC unroll 8
            for (std::size_t at = 0; at < look_count; ++at)
                prefetch_<PrefetchAccess::write>(set[at]);
        }
    }

    // Asks for one look place of the message of turn, to read it.  An index at or past
    // look_count asks for the last look place.
    [[gnu::always_inline]] void ask(TurnCount turn, LookIndex at) const noexcept
        requires has_looks
    {
        prefetch_<PrefetchAccess::read>(looked_[turn.value_ & 1][place_of_(at)]);
    }

    // The item of the message of turn, when that look place holds it.
    [[nodiscard, gnu::always_inline]] Option<T> look(TurnCount turn, LookIndex at) const noexcept
        requires has_looks
    {
        return load_(looked_[turn.value_ & 1][place_of_(at)], turn);
    }

    // The item of the message of turn, when the poll place holds it.
    [[nodiscard, gnu::always_inline]] Option<T> poll(TurnCount turn) const noexcept { return load_(polled_, turn); }

    // The same, with a read that starts at the end of chain.
    [[nodiscard, gnu::always_inline]] Option<T> poll_after(TurnCount turn, WorkChain const& chain) const noexcept {
        return chain.with_held(polled_, [turn] [[gnu::always_inline]] (Place const& place) noexcept -> Option<T> {
            return load_(place, turn);
        });
    }

private:
    // The place of a look index.  With 8 places each index has one, and the compiler drops
    // the compare.
    [[nodiscard, gnu::always_inline]] static std::size_t place_of_(LookIndex at) noexcept {
        std::size_t const place = at.raw();
        return place < look_count ? place : look_count - 1;
    }

    [[gnu::always_inline]] static void store_(Place& place, TurnCount turn, T const& item) noexcept {
        place.item.store(item);
        place.turn.store_release(turn.value_);
    }

    [[nodiscard, gnu::always_inline]] static Option<T> load_(Place const& place, TurnCount turn) noexcept {
        if (place.turn.load_acquire() != turn.value_) return none;
        return Option<T>::some(place.item.load());
    }

    template <PrefetchAccess Access>
    [[gnu::always_inline]] static void prefetch_(Place const& place) noexcept {
        prefetch<Access, 3>(place.turn);
        if constexpr (Place::lines == 2) prefetch_byte<Access, 3, detail::turn_line_bytes>(place);
    }
};

}  // namespace foundation::core
