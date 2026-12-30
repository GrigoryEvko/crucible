#pragma once

// The small list of the Region family: up to Inline elements in the object
// itself, and the elements on the heap past them.
//
//   SmallList<T, Inline>   the elements in the order of their appends.  The
//                       first Inline elements live in the list, with no heap
//                       allocation.  The append past them moves each element
//                       to storage on the heap, and each later growth doubles
//                       that storage, up to the maximum of the mint
//
// Mint
//   mint_small_list<T, Inline>(maximum)
//                       the one door: an empty list that holds no heap
//                       storage.  No append takes the list past maximum
//                       elements.  A mint allocates nothing, so it takes no
//                       allocation capability.  A maximum past the largest
//                       count of a View becomes that count
//
// Operations
//   append(alloc, value)   puts value after the last element, and gives Unit,
//                       or Full<T> when the list holds maximum elements.  The
//                       allocation capability comes first, so each growth
//                       shows at its call.  An append below Inline elements
//                       allocates nothing
//   take_last()         moves the last element out as an Option<T>, or gives
//                       no value for an empty list
//   size(), is_empty(), clear()
//
// Frame doors
//   with_view(body)     calls body with the View of the const elements, and
//                       gives the result of body.  The View gives
//                       get(position), the loop and the iteration verbs
//                       reverse(), windows<W>() and chunks<W>().  A body that
//                       writes the elements takes with_mut
//   with_mut(std::move(list), body)
//                       the list moves into the frame of the door, body gets
//                       the ViewMut of the elements, and the door gives the
//                       list back (foundation/core/Frame.h)
//
// Why a frame door and no view() or get()
//   An append can move each element: the append past Inline moves them to the
//   heap, and each growth moves them to larger storage.  A move of the list
//   moves the inline elements too.  So a View or a Ref of an element that
//   outlives one call would dangle after the next append or move.  The list
//   gives no View, no Ref and no cursor out of a frame.  The frame doors count
//   their lends (foundation/core/LendCount.h): an append, a take, a clear, a
//   move and the end of the list while a door lends the elements end the
//   process, in each build.
//
// Growable contiguous run
//   A SmallList is the one owner whose elements are in one contiguous run that
//   grows.  with_view gives one View of all the elements, with_mut writes them,
//   and the list has take_last, clear and a maximum.  It holds only the elements
//   of the next section.  No owner gives such a run of other elements.  A
//   SegmentList (foundation/core/SegmentList.h) holds them in segments, and no
//   append moves one, so it gives a Ref and a cursor.  A count that is known at
//   the start is a HeapArray, and a bounded count is a FixedList.
//
// Element
//   The element is trivially copyable and trivially destructible, and its
//   alignment is at most 8.  The owner core of foundation/core/Owner.h moves
//   the state of an owner by its bytes, and the inline elements live in that
//   state, so a move of the list copies their bytes.  An element with a move
//   of its own, such as a Box or a linear handle, needs an owner core that
//   moves the inline elements one by one.  A list of such elements is a
//   SegmentList.  The bound of the alignment keeps the state free of padding.
//
// The state of a list holds no pointer into its own inline elements, because
// a move copies the state to a different address.  The first element is the
// heap storage when the list holds one, and the inline slots else.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Heap.h>
#include <foundation/core/LendCount.h>
#include <foundation/core/List.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Storage.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <new>
#include <type_traits>

namespace foundation::core {

// The element of a SmallList (the element).  The list copies its elements as
// bytes, and an element can hold an address (detail::ByteCopyElement of
// foundation/core/CopyElement.h): a growth and a move of the list move the
// elements to other storage, and the old storage then holds no element, so the
// list makes no second holder of the address.
template <class T>
concept SmallListElement = OwnedElement<T> && detail::ByteCopyElement<T> && alignof(T) <= 8;

// A count of inline elements: not zero, and not past the largest View.
template <class T, std::size_t Inline>
concept SmallListInline = IndexCount<Inline> && ViewExtent<T, Inline>;

// Place is the type of the token of the heap storage, or the word of a member that tells
// when the storage ends (the place and the owner of a member of
// foundation/core/Storage.h).
template <class T, std::size_t Inline, OwnerPlace Place = Alloc>
    requires SmallListElement<T> && SmallListInline<T, Inline>
class SmallList;

namespace detail {

// The bytes of the inline slots, rounded up to a word, so the fields after
// them start at a word with no padding.
template <class T, std::size_t Inline>
inline constexpr std::size_t small_slot_bytes_ = (Inline * sizeof(T) + 7) / 8 * 8;

// The inline slots of a SmallList: Inline elements, and the bytes that round
// them up to a word.  The default constructor zeroes the bytes and starts no
// element, so an element with no default constructor passes.  An append
// starts the element of a slot, and no code reads a slot at or past the
// count.  The slots are trivially copyable, so the core copies them with the
// state.
template <class T, std::size_t Inline>
union[[= ::foundation::core::counted_slots{}]] SmallSlots {
private:
    T elements_[Inline];
    unsigned char bytes_[small_slot_bytes_<T, Inline>];

    // Only a list of a SmallListState reaches a slot.
    template <class Element, std::size_t Count, OwnerPlace Place>
        requires SmallListElement<Element> && SmallListInline<Element, Count>
    friend class ::foundation::core::SmallList;

    // The first slot.
    [[nodiscard]] constexpr T* first() noexcept { return elements_; }
    [[nodiscard]] constexpr T const* first() const noexcept { return elements_; }

public:
    constexpr SmallSlots() noexcept : bytes_{} {}
};

// The lend count of a SmallList, in one byte of its state.
using SmallListLends = LendCount<unsigned char>;

// Ends the process while a frame door lends the elements (the lend count).
constexpr void refuse_lent_list_change_(SmallListLends const& lends) noexcept {
    if (lends.is_lent()) [[unlikely]] {
        report_lent_owner_change_();
    }
}

namespace owner {

// The fields of a SmallList.  The heap storage holds capacity elements, or it
// is null while the elements are inline, and then the capacity is the smaller
// of Inline and the maximum.  So the capacity is never above the maximum, and
// an append with room makes one compare.  A moved-from list keeps its
// maximum.  The lend count is mutable, because a frame door of a const list
// lends it too (foundation/core/LendCount.h).
template <class T, std::size_t Inline, StoragePlace Place>
    requires SmallListElement<T> && SmallListInline<T, Inline>
struct SmallListState {
    using owner_state_mark = OwnerStateMark;
    // The heap storage of a SmallList: each take of its growth and each give read
    // these facts (the facts of foundation/core/Storage.h).
    using facts = BoundedCount<T, alignof(T), Place>;

    SmallSlots<T, Inline> slots{};

    static_assert(PaddedListFits<SmallSlots<T, Inline>, 1>,
                  "SmallList<T, Inline> holds a list of more than padded_list_limit (63) elements with a padding bit "
                  "that GCC clears.  The member of bytes of SmallSlots must fill the union, so GCC clears no bit of "
                  "the slots");

    T* heap = nullptr;
    std::size_t count = 0;
    std::size_t capacity = 0;
    std::size_t maximum = 0;
    mutable SmallListLends lends{};
    FixedArray<unsigned char, 7> padding_{};

    // The capacity of the inline slots of a list of at most maximum
    // elements: the smaller of Inline and the maximum.
    [[nodiscard]] static constexpr std::size_t inline_capacity_(Quantity<unit::Element, std::size_t> maximum) noexcept {
        return maximum.raw() < Inline ? maximum.raw() : Inline;
    }

    [[nodiscard]] static constexpr SmallListState emptied(SmallListState const& state) noexcept {
        refuse_lent_list_change_(state.lends);
        SmallListState empty{};
        empty.capacity = inline_capacity_(Quantity<unit::Element, std::size_t>{state.maximum});
        empty.maximum = state.maximum;
        return empty;
    }

    // The block of a SmallList: its heap storage, and no block while the elements are
    // inline (the blocks of an owner of foundation/core/Storage.h).  Each element is
    // trivially destructible, so no element needs an end.
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(SmallListState const& state) noexcept {
        return HeldBlock<facts>{state.heap, ElementCount{state.capacity}};
    }
    [[nodiscard]] static constexpr SmallListState with_block(SmallListState const& state,
                                                             HeldBlock<facts> block) noexcept {
        SmallListState next = state;
        next.heap = block.first;
        next.capacity = block.count.raw();
        return next;
    }
    static constexpr void refuse_change(SmallListState const& state) noexcept { refuse_lent_list_change_(state.lends); }
};

}  // namespace owner

}  // namespace detail

// The arguments of mint_small_list: an element and a count of inline slots.
template <class T, std::size_t Inline>
concept CanMintSmallList = SmallListElement<T> && SmallListInline<T, Inline>;

// The mint is the friend of the list, and the list has one private
// constructor.
template <class T, std::size_t Inline, StoragePlace Place = Alloc>
    requires CanMintSmallList<T, Inline>
[[nodiscard]] constexpr SmallList<T, Inline, Place>
mint_small_list(Quantity<unit::Element, std::size_t> maximum) noexcept;

template <class T, std::size_t Inline, OwnerPlace Place>
    requires SmallListElement<T> && SmallListInline<T, Inline>
class [[nodiscard]][[= ::foundation::lifetime::no_start_over_bytes{}]] SmallList final
    : public OwnerCore<detail::owner::SmallListState<T, Inline, detail::block_place_t<Place>>,
                       SmallList<T, Inline, Place>> {
    using BlockPlace = detail::block_place_t<Place>;
    using State = detail::owner::SmallListState<T, Inline, BlockPlace>;
    using Core = OwnerCore<State, SmallList>;
    // The key of the run, for the frame door lend_frame_run_, a friend.
    using Core::run_key_;

    // The first element: the heap storage, or the inline slots.
    [[nodiscard]] constexpr T* first_() noexcept {
        return this->state_.heap != nullptr ? this->state_.heap : this->state_.slots.first();
    }
    [[nodiscard]] constexpr T const* first_() const noexcept {
        return this->state_.heap != nullptr ? this->state_.heap : this->state_.slots.first();
    }

    // Moves each element into heap storage of the next capacity, and gives
    // the old heap storage back.  The slots of the heap storage past the
    // count are poisoned (the spare storage of Heap.h), and the inline slots
    // are not, because a move of the list copies their bytes.  The count is
    // the capacity, and it is below the maximum.  The elements are trivially
    // copyable, so one copy of bytes moves them.  Complexity: one allocation
    // and O(size()) bytes.
    [[gnu::cold, gnu::noinline]] void grow_(detail::PlaceRight<BlockPlace> right) noexcept {
        using Facts = typename State::facts;
        State& state = this->state_;
        std::size_t const count = state.count;
        std::size_t const next = detail::next_capacity_(state.capacity, count + 1, state.maximum, sizeof(T));
        T* const target = detail::take_storage_<Facts>(
            right, Facts::count::check(next).expect("the next storage of a SmallList is a layout"));
        if (count != 0) {
            __builtin_memcpy(static_cast<void*>(target), static_cast<void const*>(first_()), count * sizeof(T));
        }
        detail::OwnerBlocks::give_blocks(state);
        state.heap = target;
        state.capacity = next;
        detail::poison_slots_(state.heap + count, next - count);
    }

    // The empty list of at most maximum elements.  Only mint_small_list
    // calls it.
    constexpr explicit SmallList(Quantity<unit::Element, std::size_t> maximum) noexcept : Core{} {
        this->state_.capacity = State::inline_capacity_(maximum);
        this->state_.maximum = maximum.raw();
    }

    template <class U, std::size_t OtherInline, StoragePlace OtherPlace>
        requires CanMintSmallList<U, OtherInline>
    friend constexpr SmallList<U, OtherInline, OtherPlace>
    mint_small_list(Quantity<unit::Element, std::size_t> maximum) noexcept;

public:
    using element_type = T;

    // The core of foundation/core/Owner.h gives the moves and the end of a
    // list.  A move copies the bytes of the inline elements.
    constexpr SmallList(SmallList&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    constexpr SmallList& operator=(SmallList&&) noexcept
        requires(!StayingPlace<Place>)
    = default;

    SmallList(SmallList const&) = delete("a copy of a SmallList past its inline slots allocates, and no allocation "
                                         "capability shows at a copy");
    SmallList& operator=(SmallList const&) = delete("a copy of a SmallList past its inline slots allocates, and no "
                                                    "allocation capability shows at a copy");

    CRUCIBLE_OWNER_OF_A_MEMBER(SmallList, SmallList<T, Inline, End>);

    [[nodiscard]] constexpr std::size_t size() const noexcept { return this->state_.count; }
    [[nodiscard]] constexpr bool is_empty() const noexcept { return this->state_.count == 0; }

    // Puts value after the last element, or gives Full<T> when the list
    // holds maximum elements.  The capacity is never above the maximum, so an
    // append with room compares the count with the capacity only.  A full
    // storage then compares the count with the maximum, and grows below it.
    // An append below Inline elements allocates nothing.  A lent list ends
    // the process (the lend count).  The token is that of the place of the list.
    template <class Marker>
        requires StoragePlace<Marker> && std::same_as<Marker, BlockPlace>
    [[nodiscard]] constexpr Result<Unit, Full<T>> append(Marker allocation, T value) & noexcept {
        State& state = this->state_;
        detail::refuse_lent_list_change_(state.lends);
        if (state.count == state.capacity) [[unlikely]] {
            if (state.count == state.maximum) {
                return err(Full<T>{});
            }
            grow_(allocation);
        }
        if (state.heap != nullptr) {
            detail::unpoison_slots_(state.heap + state.count, 1);
        }
        ::new(static_cast<void*>(first_() + state.count)) T(value);
        ++state.count;
        return Unit{};
    }

    // Moves the last element out, or gives no value for an empty list.  One
    // compare.  A lent list ends the process (the lend count).
    [[nodiscard]] constexpr Option<T> take_last() & noexcept {
        State& state = this->state_;
        detail::refuse_lent_list_change_(state.lends);
        if (state.count == 0) {
            return Option<T>{none};
        }
        --state.count;
        Option<T> taken = Option<T>::some(T{first_()[state.count]});
        if (state.heap != nullptr) {
            detail::poison_slots_(state.heap + state.count, 1);
        }
        return taken;
    }

    // The list then holds no element, and it keeps its storage.  The heap
    // storage is then poisoned (the spare storage of Heap.h).  A lent list
    // ends the process (the lend count).  The annotation empties_holder says
    // that no element stays, so a holder of a borrow keeps no loan past it.
    [[= ::foundation::linear::empties_holder{}]] constexpr void clear() & noexcept {
        detail::refuse_lent_list_change_(this->state_.lends);
        this->state_.count = 0;
        if (this->state_.heap != nullptr) {
            detail::poison_slots_(this->state_.heap, this->state_.capacity);
        }
    }

    // The frame door of the elements (the frame doors): body gets the View
    // of the const elements, and the list lends them until body returns.  The
    // result of body holds no borrow.  A body that writes the elements takes
    // with_mut, so no two Views of one list write the same elements.  The
    // body passes the gates of a body (FrameGates of
    // foundation/core/DoorGates.h).
    template <class Body>
        requires ::foundation::linear::LentCall<Body, View<T const>>
              && HoldsNoBorrow<::foundation::linear::lent_result_t<Body, View<T const>>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<Body, View<T const>>
        with_view(Body&& body) const& noexcept(::foundation::linear::LentNothrowCall<Body, View<T const>>) {
        [[maybe_unused]] auto const lend = this->state_.lends.lend();
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body),
                                            View<T const>{this->run_key_(), first_(), this->state_.count});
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
        requires StoringBody<Body> && ::foundation::linear::LentCall<Body, View<T const>>
                  && HoldsNoBorrow<::foundation::linear::lent_result_t<Body, View<T const>>>
    void with_view(Body&& body) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The lend of the elements to the free frame door with_mut of
    // foundation/core/Array.h (MovedFrameOwner, the lend count): body gets the
    // View of the elements, and the list lends them until body returns.  The
    // key of a frame keeps each caller outside the base out, so only with_mut
    // gives a View that writes the elements.  The list lives in the frame of
    // with_mut, and no body can name it.
    template <class Body>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& /*key*/, SmallList& list,
                                                    Body&& body) noexcept {
        [[maybe_unused]] auto const lend = list.state_.lends.lend();
        return ::foundation::linear::call_lent(static_cast<Body&&>(body),
                                               View<T>{SmallList::run_key_(), list.first_(), list.state_.count});
    }

    // A body whose result holds a borrow binds to this overload, so the
    // refusal gives its reason.
    template <class Body>
        requires ::foundation::linear::LentCall<Body, View<T const>>
                  && (!HoldsNoBorrow<::foundation::linear::lent_result_t<Body, View<T const>>>)
    void with_view(Body&& body) const& = delete("the result of a frame door holds no borrow: the next append can move "
                                                "the elements of the list.  Give a value with no reference and no "
                                                "address");
    template <class Body>
    void with_view(Body&& body) && = delete("a frame door of a temporary SmallList lends elements that the full "
                                            "expression ends");
    template <class Body>
    void with_view(Body&& body) const&& = delete("a frame door of a temporary SmallList lends elements that the full "
                                                 "expression ends");
};

// The one door of a SmallList: an empty list of at most maximum elements.  It
// allocates nothing, so it takes no token, and a caller names a place other than
// the heap of its thread.  Complexity: O(Inline) bytes of zero.
template <class T, std::size_t Inline, StoragePlace Place>
    requires CanMintSmallList<T, Inline>
[[nodiscard]] constexpr SmallList<T, Inline, Place>
mint_small_list(Quantity<unit::Element, std::size_t> maximum) noexcept {
    std::size_t const largest = max_view_count(sizeof(T));
    std::size_t const wanted = maximum.raw();
    return SmallList<T, Inline, Place>{Quantity<unit::Element, std::size_t>{wanted < largest ? wanted : largest}};
}

}  // namespace foundation::core
