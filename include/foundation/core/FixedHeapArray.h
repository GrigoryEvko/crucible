#pragma once

// The fixed heap array of the Region family: exactly N elements on the heap,
// at the alignment Align.
//
//   FixedHeapArray<T, N, Align>
//                       N elements in storage of the allocation door, which
//                       the mint fills.  The count is in the type, as for a
//                       FixedArray, and the elements are on the heap, as for
//                       a HeapArray.  So a large run, such as a ring of a
//                       million records, has a View of a fixed extent, and
//                       the object that holds the array holds only a pointer
//   FixedHeapArray<T, N, Align, Place>
//                       the same in storage of a place other than the heap of
//                       the calling thread (the place of
//                       foundation/core/Storage.h)
//
// Mint
//   mint_fixed_heap_array<T, N, Align>(alloc, fill)
//                       N copies of fill.  The allocation capability comes
//                       first, so the allocation shows at its call
//
// Reads
//   size()              N, a constant
//   view()              the View<T const, N> of the elements.  A View of a
//                       temporary array is refused
//   for (x : array)     each element, in order, as T const&
//   at(index)           the element at an Index<N> or at index<I>(), with no
//                       check: the type of the index proves the bound
// Each read comes from a base of doors of foundation/core/Array.h: view() and
// the loop from RunReadVerbs, and at() from FixedRunDoors.
//
// Writes
//   array.set(index, value), array.exchange(index, value),
//   array.update(index, body), array.fill(value), array.copy_from(view) and
//   array.copy_window(start, view)
//                       the value doors, as a FixedArray has them
//                       (foundation/core/Array.h)
//   array.with_element(index, body)
//                       body gets the element at an Index<N> in place, as T&
//                       when two threads can write one element at the same
//                       time, such as an Atomic, and as T const& in each
//                       other case, and the door gives the result of body
// The result of each body holds no borrow.  An array opens no frame of its run,
// as a FixedArray opens none (the frame door of foundation/core/Array.h).
//
// Holder
//   A holder Keyed of foundation/core/Keyed.h holds the array beside the one
//   key of its frames, and its doors lend the run and each element in place:
//     Keyed<FixedHeapArray<T, N>, Brand> holder{fixed_heap_array_owner<T, N>, alloc, fill}
//     auto holder = mint_keyed(fixed_heap_array_owner<T, N>, alloc, fill)
//     holder.with_mut(body)
//     holder.with_element(index, body)
//   body of with_mut gets the ViewMut<T, Fresh, N> of the elements in place,
//   with the scope brand of the frame, and the door writes no byte of the
//   array and copies no element.  The gate of each door of the holder refuses
//   a body that reaches the holder.
//
// Owner
//   The array does not copy and does not move.  The mint gives a prvalue, so
//   the initializer of a member or of a local takes the array with no move.
//   Thus an array holds its storage from its mint to its end, and no door
//   tests a null pointer.  The array is an owner on the core of
//   foundation/core/Owner.h, and its state is the pointer alone, because the
//   facts of its storage hold the count (ConstantCount of
//   foundation/core/Storage.h).  Its end ends each element and gives the storage
//   back.  An element of a linear type is refused, because an array that does
//   not move cannot give such an element back.
//
// End of the array
//   The end of an array ends its elements, from the last, as the end of a
//   FixedArray does (foundation/core/Array.h).  The count is in the type, so no
//   state tells that an element ended.  The end of the array is the end of its
//   scope, and the kind stale-borrow refuses a later use by name.  Only the code
//   of an element can come in between, and a read of the array by it through a
//   second name reads an ended element.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
#include <foundation/core/Storage.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

// The arguments of mint_fixed_heap_array: the arguments of mint_heap_array,
// a count that an Index, a View of a fixed extent and a layout of the element
// at the alignment can hold, and an element that a holder can drop.  So a
// count past the layout fails at compile time.
template <class T, std::size_t N, std::size_t Align, class Marker>
concept CanMintFixedHeapArray = CanMintHeapArray<T, Align, Marker> && IndexCount<N> && ViewExtent<T, N>
                             && (N <= ::foundation::alloc::kMostLayoutObjects<T, Align>) && DroppablePayload<T>;

template <class T, std::size_t N, std::size_t Align, StoragePlace Place = Alloc>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
          && DroppablePayload<T>
class FixedHeapArray;

namespace detail::still_owner {

// The field of a FixedHeapArray: the first of its N elements, or null when it
// holds none.  The count is in the facts, so the state keeps none.
template <class T, std::size_t N, std::size_t Align, StoragePlace Place>
struct FixedHeapArrayState {
    using owner_state_mark = OwnerStateMark;
    // The storage of a FixedHeapArray: the take of its mint and the give of its end
    // read these facts (the facts of foundation/core/Storage.h).
    using facts = ConstantCount<T, N, Align, Place>;

    T* first = nullptr;

    [[nodiscard]] static constexpr FixedHeapArrayState emptied(FixedHeapArrayState const& /*state*/) noexcept {
        return FixedHeapArrayState{};
    }

    // The block of a FixedHeapArray (the blocks of an owner of
    // foundation/core/Storage.h).
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(FixedHeapArrayState const& state) noexcept {
        return HeldBlock<facts>{state.first};
    }
    [[nodiscard]] static constexpr FixedHeapArrayState with_block(FixedHeapArrayState const& /*state*/,
                                                                  HeldBlock<facts> block) noexcept {
        return FixedHeapArrayState{block.first};
    }
    static constexpr void end_elements(FixedHeapArrayState const& state) noexcept {
        end_array_elements_(state.first, N);
    }
};

}  // namespace detail::still_owner

// The door of a FixedHeapArray to the raw constructors of a View (the doors of
// the owners above this header in foundation/core/Region.h).  The invariant:
// the array builds its N elements at its mint, it does not move, and it holds
// its storage to its end.  So the first element starts a run of N live
// elements, and the View of a fixed extent N holds live elements only.
// FixedHeapArray is the one friend, and a home owner row of
// utils/rule-table.txt keeps this definition in this header.
class FixedHeapArrayCountDoor final : ::foundation::NoObject<FixedHeapArrayCountDoor> {
    template <class T, std::size_t N, std::size_t Align, StoragePlace Place>
        requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
              && DroppablePayload<T>
    friend class FixedHeapArray;

    // The N live elements from first.
    template <std::size_t N, class T>
    [[nodiscard]] static constexpr View<T, N> held_run_(T* first) noexcept {
        return View<T, N>{first};
    }
};

template <class T, std::size_t N, std::size_t Align = alignof(T), StoragePlace Place>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
              && DroppablePayload<T>
class [[nodiscard]][[= ::foundation::transfer::by_arguments<0>{}]] FixedHeapArray final
    : public RunReadVerbs<FixedHeapArray<T, N, Align, Place>, T, N, N, ReadVerbSet::view_and_loop>,
      public FixedRunDoors<FixedHeapArray<T, N, Align, Place>, T, N>,
      public OwnerCore<detail::still_owner::FixedHeapArrayState<T, N, Align, Place>,
                       FixedHeapArray<T, N, Align, Place>> {
    using State = detail::still_owner::FixedHeapArrayState<T, N, Align, Place>;
    using Core = OwnerCore<State, FixedHeapArray>;
    // The proof of a take that the mint holds the token of the place.
    using Right = detail::PlaceRight<typename State::facts::place>;

    // The first element.  The mint gives storage of N elements, and the array
    // does not move, so the storage lives until the end of the array.
    [[nodiscard]] constexpr T* first_() noexcept { return this->state_.first; }
    [[nodiscard]] constexpr T const* first_() const noexcept { return this->state_.first; }

    // The read verbs view and the loop come from the base RunReadVerbs, as the
    // row of the lend table names them, and at from the base FixedRunDoors.
    // The two empty bases stand before the core.
    using Reads = RunReadVerbs<FixedHeapArray, T, N, N, ReadVerbSet::view_and_loop>;

    // The View of the const elements, which view() of the base gives with the
    // key RunReadKey that only the base builds.  A write takes with_element
    // for one element, or a door of a holder Keyed for the run, so no two
    // Views of one array write the same elements.
    [[nodiscard]] friend constexpr View<T const, N> read_run_(RunReadKey const& /*key*/, FixedHeapArray const& array
                                                              CRUCIBLE_LIFETIMEBOUND) noexcept {
        return FixedHeapArrayCountDoor::held_run_<N>(array.first_());
    }
    friend void read_run_(RunReadKey const& key, FixedHeapArray const&& array) =
        delete("the run of a temporary array ends with the full expression: name the array first");

public:
    using element_type = T;

    // N copies of fill in new storage at the alignment Align, with the key
    // that only HeapArrayDoor builds.  Only the mint holds the key.  The loop
    // runs a cursor to the end of the storage, as the loops of a HeapArray do.
    // Complexity: one allocation and N copies.
    FixedHeapArray(detail::HeapArrayKey const& /*key*/, Right const& right, T const& fill) noexcept {
        T* const first = static_cast<T*>(detail::take_storage_<typename State::facts>(right));
        T* const end = first + N;
        for (T* slot = first; slot != end; ++slot) {
            ::new(static_cast<void*>(slot)) T(fill);
        }
        this->state_ = State{first};
    }

    // The array promises its N elements to its end, so the state names the
    // storage until each element ended (the end of the array).  The core then
    // finds an empty state, and it gives nothing back a second time.
    constexpr ~FixedHeapArray() {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            Core::release_held_(this->state_);
            this->state_ = State{};
        }
    }

    FixedHeapArray(FixedHeapArray const&) =
        delete("a FixedHeapArray owns its storage alone: a copy would free the storage two times");
    FixedHeapArray& operator=(FixedHeapArray const&) =
        delete("a FixedHeapArray owns its storage alone: a copy would free the storage two times");
    FixedHeapArray(FixedHeapArray&&) = delete(
        "a FixedHeapArray holds its storage from its mint to its end, so no door tests a null pointer: initialize "
        "the holder from the mint");
    FixedHeapArray& operator=(FixedHeapArray&&) = delete(
        "a FixedHeapArray holds its storage from its mint to its end, so no door tests a null pointer: initialize "
        "the holder from the mint");

    [[nodiscard]] static constexpr std::size_t size() noexcept { return N; }

    // The run of the elements for the base, with the key of a frame, as for
    // a FixedArray.
    [[nodiscard]] friend constexpr View<T, N> frame_run_(detail::FrameKey const& /*key*/,
                                                         FixedHeapArray& array) noexcept {
        return FixedHeapArrayCountDoor::held_run_<N>(array.first_());
    }

    // The element at a proven index for the base, with the key of a frame, as
    // for a FixedArray.
    [[nodiscard]] friend constexpr T& frame_element_(detail::FrameKey const& /*key*/, FixedHeapArray& array,
                                                     Index<N> index) noexcept {
        return array.first_()[index.raw()];
    }

    // The read at(index), the value doors set, exchange, update, fill,
    // copy_from and copy_window, the element door with_element, and the
    // refused frame door with_mut come from the base FixedRunDoors of
    // foundation/core/Array.h, as for a FixedArray.  Each door reads the run through frame_run_ above, and one
    // element through frame_element_.
};

// The one door of a FixedHeapArray: N copies of fill at the alignment Align,
// in new storage of a place.  The token of the place comes first, so the
// allocation shows at its call, and its type is the place of the array.  The
// result is a prvalue, so its holder takes it with no move.  Complexity: one
// allocation and N copies.
template <class T, std::size_t N, std::size_t Align = alignof(T), class Marker>
    requires CanMintFixedHeapArray<T, N, Align, Marker>
[[nodiscard]] FixedHeapArray<T, N, Align, Marker> mint_fixed_heap_array(Marker allocation, T const& fill) noexcept {
    return FixedHeapArray<T, N, Align, Marker>{detail::HeapArrayDoor::key(), allocation, fill};
}

// The maker of the FixedHeapArray of a holder Keyed (foundation/core/Keyed.h),
// of N copies of a value.  The holder builds the array in place, because the
// array does not move:
//   auto holder = mint_keyed(fixed_heap_array_owner<T, N>, alloc, fill);
//   Keyed<FixedHeapArray<T, N>, Brand> holder{fixed_heap_array_owner<T, N>, alloc, fill};
// The maker takes the proof of Unkeyed (MintedBrand of
// foundation/core/KeyedMint.h), which only a holder gives, so it builds an
// array only for a holder.  The allocation capability comes first of the
// arguments, so the allocation shows at the call.  Complexity: one allocation
// and N copies.
template <class T, std::size_t N, std::size_t Align = alignof(T)>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
          && DroppablePayload<T>
struct FixedHeapArrayOwner final {
    template <class Marker>
        requires CanMintFixedHeapArray<T, N, Align, Marker>
    [[nodiscard]] FixedHeapArray<T, N, Align, Marker> operator()(MintedBrand<Unkeyed> /*proof*/, Marker allocation,
                                                                 T const& fill) const noexcept {
        return FixedHeapArray<T, N, Align, Marker>{detail::HeapArrayDoor::key(), allocation, fill};
    }
};

template <class T, std::size_t N, std::size_t Align = alignof(T)>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
          && DroppablePayload<T>
inline constexpr FixedHeapArrayOwner<T, N, Align> fixed_heap_array_owner{};

}  // namespace foundation::core
