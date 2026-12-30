#pragma once

// The growable text of the Region family, with a maximum that its mint states,
// and the text that it gives after its last append.  A list that grows is a
// SegmentList (foundation/core/SegmentList.h), whose elements do not move, or a
// SmallList (foundation/core/SmallList.h).
//
//   GrowText        the characters on the heap
//   HeapText        the characters of a GrowText after its last append, which
//                   no operation changes
//
// Mint
//   mint_grow_text(maximum)      the one door of a GrowText: an empty text
//                       that holds no storage.  No append takes the text past
//                       maximum characters
// The mint allocates nothing, so it takes no allocation capability.  A maximum
// past the largest count of a View becomes that count.
//
// Operations of a GrowText
//   append(alloc, text)    puts the characters of a TextView, of a
//                       View<char const>, of a second GrowText or one
//                       character after the last one, and gives Unit, or
//                       Full<char> when they do not fit
//                       below the maximum.  A refused append changes nothing
//   try_append(alloc, text)
//                       puts the characters of a TextView or of a
//                       View<char const> after the last one, with the growth
//                       from the door of the allocation door that can fail.
//                       It gives Unit, GrowRefusal::full past the maximum, or
//                       the GrowRefusal of the AllocError of a refused growth
//                       (the try append).  A refused append changes nothing
//   append_self(alloc, offset, count)
//                       puts the count characters of the text from offset after
//                       the last one, as append does.  The growth copies them
//                       before it gives the old storage back
//   size() and clear()  as FixedText gives them
//   freeze(std::move(text))
//                       gives the characters to a HeapText with no copy, and
//                       leaves the text empty with its maximum
//   with_view(body)     the frame door: calls body with the TextView of the
//                       characters, and gives the result of body
// The frame door lends the storage of the text to the body for the time of the
// call (the lend count).  It is the only read of the characters, so no borrow of
// a GrowText outlives its frame.
//
// The allocation capability comes first in each append, so each growth shows
// at its call.  A growth doubles the capacity, up to the maximum, and an
// exhausted memory ends the process in the allocation door of
// foundation/core/Heap.h.  The first storage holds one cache line.  The text has
// no reserve and no resize.
//
// Try append
//   A text that holds data from outside the program, such as the bytes of a
//   file, grows through try_append.  Its growth takes the door of
//   foundation/core/Heap.h that can fail, so a growth that the host refuses
//   gives a GrowRefusal in place of the end of the process.  The refusal full
//   is the Full<char> of append.  Each other refusal is the AllocError of the
//   same name (grow_refusal_of), so a reader can tell a text past its maximum
//   from a host with no memory for it.
//
// A growth moves each character into new storage, so it would end each borrow of
// the text.  So the text gives no TextView and no cursor out of a frame.  A text
// appends a part of itself through append_self, which copies the characters
// before the growth gives the old storage back.
//
// Lend count
//   A frame door lends the storage of its owner to a body.  A growth would
//   move that storage, and a clear or the end of the owner would end what it
//   holds.  The door calls the body through the arm door call_arm of
//   foundation/core/DoorGates.h, so a body that reaches a writer of the owner,
//   such as a capture of it by reference, does not compile.  The rule
//   borrow-match of the quarantine plugin refuses a write of an owner of
//   static storage in the body (utils/tools/quarantine/borrow.cpp).  A
//   function that the body calls can still change the owner, so the state of the owner counts its lends in
//   a LendCount of one byte (foundation/core/LendCount.h).  An append, a
//   clear, a move, a freeze and the end of the owner while the count is not
//   zero end the process, in each build.  An append ends the process also
//   when the storage has room, so the refusal does not depend on the
//   capacity.  The count holds 255 lends, and one more ends the process.
//
//   An owner has one owner thread, and only that thread lends it, so the
//   steps of the count are plain, with no atomic step.  A frame door of an
//   owner from a second thread is a race on the count.
//
//   The result of a body holds no borrow (HoldsNoBorrow of Choice.h), so no
//   body gives the View, a Ref or an address out.  The concept refuses each
//   class that holds an address, an owner too, so a body that builds an
//   owner writes it to a variable of the caller.  A body that can store its
//   View in a variable that it captures by reference does not compile
//   (StoresNoBorrowOutside of CaptureStore.h).
//
//   A SmallList counts its lends in a LendCount of one byte too, and its doors
//   refuse the same changes.
//
// A HeapText holds the characters that a GrowText held at its freeze, and no
// operation of it changes them.  Its view() and its loop then give borrows
// that only its end or a move assignment of it ends, as the View of a
// HeapArray does.  A name that a table keeps for the life of the table is a
// HeapText.
//
// A text owns its storage alone.  A copy would allocate with no capability at
// its call, so a text does not copy.  A move gives the storage to the target
// and leaves the source empty, with its maximum.
//
// The growth of a text and the arithmetic of a capacity are cold, and their
// bodies are in src/foundation/core/Grow.cpp.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Cursor.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Full.h>
#include <foundation/core/Heap.h>
#include <foundation/core/LendCount.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Storage.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

namespace detail {

// The capacity of the next storage of a growable owner whose elements have
// element_bytes bytes: two times capacity, at least needed and at most
// maximum.  The first storage holds one cache line of elements, and at least
// one.  Where the storage has a size class (foundation/alloc/Layout.h), the capacity
// takes each element that the slot of the class holds, so the slot has no unused
// element.  needed is above zero and at most maximum, and the bytes of maximum elements
// fit in size_t.  Complexity: O(1).
[[nodiscard]] std::size_t next_capacity_(std::size_t capacity, std::size_t needed, std::size_t maximum,
                                         std::size_t element_bytes) noexcept;

// The fatal exit of a change of a lent owner (the lend count).  The call takes
// no argument, so each inlined test of a count adds only a compare and a branch
// to one call.
[[noreturn]] CRUCIBLE_COLD inline void report_lent_owner_change_() noexcept {
    fatal("an append, a clear, a move, a freeze or the end of a growable owner while a frame door lends its storage");
}

// The fatal exit of a window of append_self that does not lie in the text.
[[noreturn]] CRUCIBLE_COLD inline void report_self_window_outside_(std::size_t offset, std::size_t count,
                                                                   std::size_t size) noexcept {
    fatal("append_self got the {} characters from {} of a text of {} characters", count, offset, size);
}

// The lend count of a GrowText, in one byte of its state.
using GrowTextLends = LendCount<unsigned char>;

// Ends the process while a frame door lends the storage (the lend count).
constexpr void refuse_lent_owner_change_(GrowTextLends const& lends) noexcept {
    if (lends.is_lent()) [[unlikely]] {
        report_lent_owner_change_();
    }
}

namespace owner {

// The fields of a GrowText: the characters, or null when the capacity is
// zero.  A moved-from text keeps its maximum.  The lend count is mutable,
// because the frame door of a const text lends it too (the lend count).  The
// core empties the state at a move and gives its block back at a move assignment
// and at the end, so emptied and refuse_change refuse a lent text.
struct GrowTextState {
    using owner_state_mark = OwnerStateMark;
    // The storage of a GrowText and of the HeapText that takes it over: each take and
    // each give of the two reads these facts (the facts of
    // foundation/core/Storage.h).  The capacity is the count of the block.
    using facts = BoundedCount<char>;

    char* first = nullptr;
    std::size_t size = 0;
    std::size_t capacity = 0;
    std::size_t maximum = 0;
    mutable GrowTextLends lends{};
    FixedArray<unsigned char, 7> padding_{};

    [[nodiscard]] static constexpr GrowTextState emptied(GrowTextState const& state) noexcept {
        refuse_lent_owner_change_(state.lends);
        return GrowTextState{nullptr, 0, 0, state.maximum};
    }

    // The block of a GrowText (the blocks of an owner of
    // foundation/core/Storage.h).
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(GrowTextState const& state) noexcept {
        return HeldBlock<facts>{state.first, ElementCount{state.capacity}};
    }
    [[nodiscard]] static constexpr GrowTextState with_block(GrowTextState const& state,
                                                            HeldBlock<facts> block) noexcept {
        return GrowTextState{block.first, state.size, block.count.raw(), state.maximum};
    }
    static constexpr void refuse_change(GrowTextState const& state) noexcept { refuse_lent_owner_change_(state.lends); }
};

// The fields of a HeapText: the characters of a GrowText at its freeze, and
// the capacity of their storage, which the end gives back.  The
// characters are null when the capacity is zero.  The HeapText gives only
// const borrows of them.
struct HeapTextState {
    using owner_state_mark = OwnerStateMark;
    // The storage comes from a GrowText, so its facts are those of the GrowText.
    using facts = GrowTextState::facts;

    char* first = nullptr;
    std::size_t size = 0;
    std::size_t capacity = 0;

    [[nodiscard]] static constexpr HeapTextState emptied(HeapTextState const& /*state*/) noexcept {
        return HeapTextState{};
    }

    // The block of a HeapText.  The characters past the size stay poisoned from the
    // GrowText (the spare storage of Heap.h), and the give unpoisons each one first.
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(HeapTextState const& state) noexcept {
        return HeldBlock<facts>{state.first, ElementCount{state.capacity}};
    }
    [[nodiscard]] static constexpr HeapTextState with_block(HeapTextState const& state,
                                                            HeldBlock<facts> block) noexcept {
        return HeapTextState{block.first, state.size, block.count.raw()};
    }
};

}  // namespace owner

}  // namespace detail

// Why a try_append of a GrowText put no character (the try append).
enum class GrowRefusal : std::uint8_t {
    // The characters do not fit below the maximum of the text.
    full,
    // The growth got the AllocError of the same name from the door of the
    // allocation door that can fail.
    out_of_memory,
    window_full,
    layout_too_large,
    span_table_refused,
    root_refused,
    heap_table_full,
};

// The GrowRefusal of an AllocError of a growth.  Complexity: O(1).
[[nodiscard]] constexpr GrowRefusal grow_refusal_of(::foundation::alloc::AllocError error) noexcept {
    switch (error) {
        case ::foundation::alloc::AllocError::out_of_memory:
            return GrowRefusal::out_of_memory;
        case ::foundation::alloc::AllocError::window_full:
            return GrowRefusal::window_full;
        case ::foundation::alloc::AllocError::layout_too_large:
            return GrowRefusal::layout_too_large;
        case ::foundation::alloc::AllocError::span_table_refused:
            return GrowRefusal::span_table_refused;
        case ::foundation::alloc::AllocError::root_refused:
            return GrowRefusal::root_refused;
        case ::foundation::alloc::AllocError::heap_table_full:
            return GrowRefusal::heap_table_full;
        default:
            break;
    }
    unreachable();
}

namespace detail::owner {

// Moves the characters of a GrowText into new storage of the next capacity, puts the
// count characters at characters after them, and gives the old storage back.  The
// characters can lie in the old storage, so the copy comes before the release.  The
// count fits below the maximum and not in the storage.  The bodies of the two growths
// are in src/foundation/core/Grow.cpp, so the texts of each place share them.
// Complexity: one allocation and O(size + count) copies.
void grow_text_(GrowTextState& state, PlaceRight<Alloc> right, char const* characters, std::size_t count) noexcept;

// The same growth, with the storage from the door of the allocation door that can fail.
// A refused storage leaves the text as it was, and gives the GrowRefusal of the
// AllocError.
[[nodiscard]] Result<Unit, GrowRefusal> try_grow_text_(GrowTextState& state, PlaceRight<Alloc> right,
                                                       char const* characters, std::size_t count) noexcept;

}  // namespace detail::owner

// The two texts.  Place is Alloc, or the word of a member that tells when the storage
// ends (the owner of a member of foundation/core/Storage.h).  The plain names give the
// texts of a function.
template <OwnerPlace Place>
    requires std::same_as<detail::block_place_t<Place>, Alloc>
class GrowTextOf;
template <OwnerPlace Place>
    requires std::same_as<detail::block_place_t<Place>, Alloc>
class HeapTextOf;
using GrowText = GrowTextOf<HandedOn>;
using HeapText = HeapTextOf<HandedOn>;

// The mint is the friend of the text, whose one constructor is private.
[[nodiscard]] constexpr GrowText mint_grow_text(std::size_t maximum) noexcept;

// The door of a HeapText and a GrowText to the raw constructor of a TextView
// (the doors of a text of foundation/core/Text.h).  Its one member is
// private, and the two texts are its friends.  The invariant: the state of
// each text holds the first character and the count of its own storage, and
// a GrowText bounds the count at __PTRDIFF_MAX__.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class GrowTextDoor final : ::foundation::NoObject<GrowTextDoor> {
    template <OwnerPlace Place>
        requires std::same_as<detail::block_place_t<Place>, Alloc>
    friend class HeapTextOf;
    template <OwnerPlace Place>
        requires std::same_as<detail::block_place_t<Place>, Alloc>
    friend class GrowTextOf;

    [[nodiscard]] static constexpr TextView text_(char const* first, std::size_t size) noexcept {
        return TextView{first, size};
    }
};

// The characters that a GrowText held at its freeze.  No operation changes
// them, so a borrow of them ends only at the end or at a move assignment of
// the text.  The one door is freeze(std::move(text)) of a GrowText.
template <OwnerPlace Place>
    requires std::same_as<detail::block_place_t<Place>, Alloc>
class [[nodiscard]][[= ::foundation::lifetime::no_start_over_bytes{}]] HeapTextOf final
    : public RunReadVerbs<HeapTextOf<Place>, char, dynamic_extent, dynamic_extent, ReadVerbSet::view_and_loop>,
      public OwnerCore<detail::owner::HeapTextState, HeapTextOf<Place>> {
    using State = detail::owner::HeapTextState;
    using Core = OwnerCore<State, HeapTextOf>;
    using Core::state_;

    // The characters of a frozen GrowText.  Only freeze calls it.
    constexpr explicit HeapTextOf(State const& state) noexcept : Core{state} {}

    friend constexpr auto freeze(GrowText&& text) noexcept -> HeapText;

    // The read verbs view and the loop come from the base RunReadVerbs of
    // foundation/core/Array.h, as the row of the lend table names them.  The
    // empty base stands first, and the text stays a bare owner (BareOwner of
    // foundation/core/Owner.h).
    using Reads = RunReadVerbs<HeapTextOf, char, dynamic_extent, dynamic_extent, ReadVerbSet::view_and_loop>;

    // The characters of the text, which view() of the base gives as a
    // TextView, with the key RunReadKey that only the base builds.  No
    // operation of the text ends what the TextView borrows.  The GrowText that
    // gave the characters bounds the count at __PTRDIFF_MAX__, so the TextView
    // comes through the door of the two texts, with no check.
    [[nodiscard]] friend constexpr TextView read_run_(RunReadKey const& /*key*/,
                                                      HeapTextOf const& text CRUCIBLE_LIFETIMEBOUND) noexcept {
        return GrowTextDoor::text_(text.state_.first, text.state_.size);
    }
    friend void read_run_(RunReadKey const& key, HeapTextOf const&& text) =
        delete("the characters of a temporary text end with the full expression: name the text first");

public:
    // The core of foundation/core/Owner.h gives the moves and the end of a
    // text.
    constexpr HeapTextOf(HeapTextOf&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    constexpr HeapTextOf& operator=(HeapTextOf&&) noexcept
        requires(!StayingPlace<Place>)
    = default;

    HeapTextOf(HeapTextOf const&) =
        delete("a copy of a HeapText allocates, and no allocation capability shows at a copy");
    HeapTextOf& operator=(HeapTextOf const&) =
        delete("a copy of a HeapText allocates, and no allocation capability shows at a copy");

    CRUCIBLE_OWNER_OF_A_MEMBER(HeapTextOf, HeapTextOf<End>);

    [[nodiscard]] constexpr std::size_t size() const noexcept { return state_.size; }

    // True when the two texts hold the same characters.  Complexity: one
    // compare for each character.
    [[nodiscard]] friend constexpr bool operator==(HeapTextOf const& left, HeapTextOf const& right) noexcept {
        return left.view() == right.view();
    }
};

template <OwnerPlace Place>
    requires std::same_as<detail::block_place_t<Place>, Alloc>
class [[nodiscard]][[= ::foundation::lifetime::no_start_over_bytes{}]] GrowTextOf final
    : public OwnerCore<detail::owner::GrowTextState, GrowTextOf<Place>> {
    using State = detail::owner::GrowTextState;
    using Core = OwnerCore<State, GrowTextOf>;
    using Core::state_;

    // A text appends the characters of a text of each place.
    template <OwnerPlace Other>
        requires std::same_as<detail::block_place_t<Other>, Alloc>
    friend class GrowTextOf;

    // Puts the count characters at characters after the last one, in the
    // storage that has room for them.  The characters can lie in the storage
    // of this text below its count, as append_self gives them, so the copy is
    // a move of bytes.  The storage past the count is poisoned (the spare
    // storage of Heap.h), so a build with AddressSanitizer reports characters
    // from there.  One copy.
    void put_in_storage_(char const* characters, std::size_t count) noexcept {
        if (count != 0) {
            detail::unpoison_slots_(state_.first + state_.size, count);
            __builtin_memmove(state_.first + state_.size, characters, count);
        }
        state_.size += count;
    }

    // Puts the count characters at characters after the last one, or gives
    // Full<char> when they do not fit below the maximum.  Three compares and
    // one copy.  A lent text ends the process (the lend count).  The door is always
    // inline, so the token of the caller costs an append with room nothing.
    [[nodiscard]] CRUCIBLE_INLINE Result<Unit, Full<char>> put_(Alloc const& alloc, char const* characters,
                                                                std::size_t count) noexcept {
        detail::refuse_lent_owner_change_(state_.lends);
        if (count > state_.maximum - state_.size) [[unlikely]] {
            return err(Full<char>{});
        }
        if (count > state_.capacity - state_.size) [[unlikely]] {
            detail::owner::grow_text_(state_, alloc, characters, count);
            return Unit{};
        }
        put_in_storage_(characters, count);
        return Unit{};
    }

    // The same put as put_, with the growth from the door that can fail: the
    // refusal full for characters past the maximum, and the GrowRefusal of a
    // refused storage.  A refused put changes nothing.
    [[nodiscard]] CRUCIBLE_INLINE Result<Unit, GrowRefusal> try_put_(Alloc const& alloc, char const* characters,
                                                                     std::size_t count) noexcept {
        detail::refuse_lent_owner_change_(state_.lends);
        if (count > state_.maximum - state_.size) [[unlikely]] {
            return err(GrowRefusal::full);
        }
        if (count > state_.capacity - state_.size) [[unlikely]] {
            return detail::owner::try_grow_text_(state_, alloc, characters, count);
        }
        put_in_storage_(characters, count);
        return Unit{};
    }

    // The empty text of at most maximum characters.  Only mint_grow_text
    // calls it.
    constexpr explicit GrowTextOf(std::size_t maximum) noexcept : Core{State{nullptr, 0, 0, maximum}} {}

    friend constexpr GrowText mint_grow_text(std::size_t maximum) noexcept;

public:
    // The core of foundation/core/Owner.h gives the moves and the end of a
    // text.  The assignment gives the storage of this text back after it
    // takes the storage and the maximum of other.
    constexpr GrowTextOf(GrowTextOf&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    constexpr GrowTextOf& operator=(GrowTextOf&&) noexcept
        requires(!StayingPlace<Place>)
    = default;

    GrowTextOf(GrowTextOf const&) =
        delete("a copy of a GrowText allocates, and no allocation capability shows at a copy");
    GrowTextOf& operator=(GrowTextOf const&) =
        delete("a copy of a GrowText allocates, and no allocation capability shows at a copy");

    CRUCIBLE_OWNER_OF_A_MEMBER(GrowTextOf, GrowTextOf<End>);

    [[nodiscard]] constexpr std::size_t size() const noexcept { return state_.size; }

    // Puts one character, the characters of a text, or the characters of a
    // View after the last one, or gives Full<char> when they do not fit
    // below the maximum.  A growth moves the characters, so each append
    // ends each borrow of this text.
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, Full<char>> append(Marker allocation, char character) & noexcept {
        return put_(allocation, &character, 1);
    }
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, Full<char>> append(Marker allocation, TextView text) & noexcept {
        return put_(allocation, detail::text_first_(text), text.size());
    }
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, Full<char>> append(Marker allocation, View<char const> characters) & noexcept {
        return put_(allocation, first_of_(detail::BaseLayerRead{}, characters), characters.size());
    }

    // Puts the characters of a second text after the last one, as the append
    // of a TextView does, with no frame of the source.  The source can be this
    // text: put_ copies the characters before a growth gives the old storage
    // back.  So an arm of a frame of one text needs no write of a second text.
    template <class Marker, OwnerPlace Other>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, Full<char>> append(Marker allocation, GrowTextOf<Other> const& source) & noexcept {
        return put_(allocation, source.state_.first, source.state_.size);
    }

    // The try append: puts the characters of a text or of a View after the
    // last one, as append does, with the growth from the door of the
    // allocation door that can fail (the fallible doors of
    // foundation/alloc/Layout.h).  It gives GrowRefusal::full when the
    // characters do not fit below the maximum, and the GrowRefusal of the
    // AllocError of a refused growth.  A refused append changes nothing.  A
    // reader of data from outside the program, such as a file, takes it.
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, GrowRefusal> try_append(Marker allocation, TextView text) & noexcept {
        return try_put_(allocation, detail::text_first_(text), text.size());
    }
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, GrowRefusal> try_append(Marker allocation, View<char const> characters) & noexcept {
        return try_put_(allocation, first_of_(detail::BaseLayerRead{}, characters), characters.size());
    }

    // Puts the count characters of this text from offset after the last
    // one, or gives Full<char> when they do not fit below the maximum.  The
    // door takes the place of the characters and not a TextView, so no
    // borrow of the storage lives across the growth.  The growth copies the
    // characters before it gives the old storage back.  A window that does
    // not lie in the text ends the process.
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, Full<char>> append_self(Marker allocation, std::size_t offset,
                                                       std::size_t count) & noexcept {
        if (offset > state_.size || count > state_.size - offset) [[unlikely]] {
            detail::report_self_window_outside_(offset, count, state_.size);
        }
        return put_(allocation, state_.first + offset, count);
    }

    // The text then holds no character, and it keeps its storage, poisoned
    // (the spare storage of Heap.h).  A lent text ends the process (the lend
    // count).
    constexpr void clear() & noexcept {
        detail::refuse_lent_owner_change_(state_.lends);
        state_.size = 0;
        detail::poison_slots_(state_.first, state_.capacity);
    }

    // The frame door of the characters: body gets the TextView of the
    // characters, and the text lends its storage until body returns.  The
    // result of body holds no borrow.  The body passes the gates of a body
    // (FrameGates of foundation/core/DoorGates.h).
    template <class Body>
        requires ::foundation::linear::LentCall<Body, TextView>
              && HoldsNoBorrow<::foundation::linear::lent_result_t<Body, TextView>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<Body, TextView>
        with_view(Body&& body) const& noexcept(::foundation::linear::LentNothrowCall<Body, TextView>) {
        [[maybe_unused]] auto const lend = state_.lends.lend();
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body),
                                            GrowTextDoor::text_(state_.first, state_.size));
    }

    // A body that holds a linear value by value binds to the first overload,
    // and a body that stores a borrow outside the frame to the second, so each
    // refusal gives its reason (LinearBody and StoringBody of
    // foundation/core/DoorGates.h).  The first overload tests no call, as the
    // twin of call_lent does.
    template <class Body>
        requires LinearBody<Body>
    void with_view(Body&& body) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires StoringBody<Body> && ::foundation::linear::LentCall<Body, TextView>
                  && HoldsNoBorrow<::foundation::linear::lent_result_t<Body, TextView>>
    void with_view(Body&& body) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // A body whose result holds a borrow binds to this overload, so the
    // refusal gives its reason.
    template <class Body>
        requires ::foundation::linear::LentCall<Body, TextView>
                  && (!HoldsNoBorrow<::foundation::linear::lent_result_t<Body, TextView>>)
    void with_view(Body&& body) const& = delete("the result of a frame door holds no borrow: the next append can end "
                                                "the storage of the text.  Give a value with no reference and no "
                                                "address, or freeze the text into a HeapText");
    template <class Body>
    void with_view(Body&& body) const&& = delete("a frame door of a temporary GrowText lends storage that the full "
                                                 "expression frees");

    friend constexpr auto freeze(GrowText&& text) noexcept -> HeapText;
};

// Gives the characters of text to a HeapText with no copy, and leaves text
// empty with its maximum.  A lent text ends the process (the lend count).
// Only an rvalue freezes, so the call shows the move.  Complexity: O(1).
[[nodiscard]] constexpr auto freeze(GrowText&& text) noexcept -> HeapText {
    detail::owner::GrowTextState frozen = text.take_state_();
    return HeapText{detail::owner::HeapTextState{frozen.first, frozen.size, frozen.capacity}};
}

void freeze(GrowText& text) = delete("a freeze gives the characters away: freeze an rvalue, such as std::move(text)");
void freeze(GrowText const& text) = delete("a freeze gives the characters away, so it needs a text that is not const");

// The one door of a GrowText: an empty text of at most maximum characters.
// It allocates nothing.  Complexity: O(1).
[[nodiscard]] constexpr GrowText mint_grow_text(std::size_t maximum) noexcept {
    std::size_t const largest = max_view_count(1);
    return GrowText{maximum < largest ? maximum : largest};
}

}  // namespace foundation::core
