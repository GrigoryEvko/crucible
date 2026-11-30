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
//                       and a count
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
//   tests a null pointer.  The storage is a HeapArray of N elements that the
//   array holds alone, and its end ends each element and gives the storage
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
#include <foundation/core/Region.h>

#include <cstddef>
#include <type_traits>

namespace foundation::core {

// The arguments of mint_fixed_heap_array: the arguments of mint_heap_array,
// a count that an Index and a View of a fixed extent can hold, and an
// element that a holder can drop.
template <class T, std::size_t N, std::size_t Align, class Marker>
concept CanMintFixedHeapArray =
    CanMintHeapArray<T, Align, Marker> && IndexCount<N> && ViewExtent<T, N> && DroppablePayload<T>;

template <class T, std::size_t N, std::size_t Align>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
          && DroppablePayload<T>
class FixedHeapArray;

// The door of a FixedHeapArray to the raw constructors of a View (the doors of
// the owners above this header in foundation/core/Region.h).  The invariant:
// the array builds its HeapArray with N elements at its mint, it neither moves
// nor resizes it, and it holds it to its end.  So the first element starts a
// run of N live elements, and the View of a fixed extent N holds live
// elements only.  FixedHeapArray is the one friend, and a home owner row of
// utils/rule-table.txt keeps this definition in this header.
class FixedHeapArrayCountDoor final : ::foundation::NoObject<FixedHeapArrayCountDoor> {
    template <class T, std::size_t N, std::size_t Align>
        requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
              && DroppablePayload<T>
    friend class FixedHeapArray;

    // The N live elements from first.
    template <std::size_t N, class T>
    [[nodiscard]] static constexpr View<T, N> held_run_(T* first) noexcept {
        return View<T, N>{first};
    }
};

// The door of a FixedHeapArray to the key of the frame doors (the doors of
// the owners above foundation/core/Frame.h).  Its one member is private, and
// FixedHeapArray is its one friend.  The invariant: the array reads the run
// of the HeapArray that it holds, for its own storage.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class FixedHeapArrayFrameKeyDoor final : ::foundation::NoObject<FixedHeapArrayFrameKeyDoor> {
    template <class T, std::size_t N, std::size_t Align>
        requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
              && DroppablePayload<T>
    friend class FixedHeapArray;

    // The key of the frame doors, for the run of the array.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

template <class T, std::size_t N, std::size_t Align = alignof(T)>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
          && DroppablePayload<T>
class [[nodiscard]][[= ::foundation::transfer::by_arguments<0>{}]] FixedHeapArray final
    : public FixedRunDoors<FixedHeapArray<T, N, Align>, T, N> {
    HeapArray<T, Align> storage_;

    // The first element.  The mint gives storage of N elements, and the array
    // does not move, so the storage lives until the end of the array.
    [[nodiscard]] constexpr T* first_() noexcept {
        return first_of_(detail::BaseLayerRead{}, frame_run_(FixedHeapArrayFrameKeyDoor::key_(), storage_));
    }
    [[nodiscard]] constexpr T const* first_() const noexcept {
        return first_of_(detail::BaseLayerRead{}, storage_.view());
    }

public:
    using element_type = T;

    // N copies of fill in new storage at the alignment Align, with the key
    // that only HeapArrayDoor builds.  Only the mint holds the key.
    // Complexity: one allocation and N copies.
    FixedHeapArray(detail::HeapArrayKey const& key, T const& fill) noexcept : storage_{key, N, fill} {}

    // The array promises its N elements to its end, so the storage keeps its
    // address until each element ended (the end of the array).
    constexpr ~FixedHeapArray() {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            end_in_place_(FixedHeapArrayFrameKeyDoor::key_(), storage_);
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

    // The View of the const elements.  It borrows this array.  A write takes
    // with_element for one element, or with_mut for the run, so no two Views
    // of one array write the same elements.
    [[nodiscard]] constexpr View<T const, N> view() const& noexcept {
        return FixedHeapArrayCountDoor::held_run_<N>(first_());
    }
    void view() && = delete("a view of a temporary FixedHeapArray points into storage that the full expression frees");
    void
    view() const&& = delete("a view of a temporary FixedHeapArray points into storage that the full expression frees");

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

    // The loop `for (T const& element : array)`.
    [[nodiscard]] constexpr ViewCursor<T const> begin() const& noexcept { return view().begin(); }
    [[nodiscard]] constexpr ViewCursor<T const> end() const& noexcept { return view().end(); }
    void begin() && = delete("a cursor of a temporary FixedHeapArray points into storage that the full expression "
                             "frees");
    void end() && = delete("a cursor of a temporary FixedHeapArray points into storage that the full expression frees");
    void begin() const&& = delete("a cursor of a temporary FixedHeapArray points into storage that the full "
                                  "expression frees");
    void end() const&& = delete("a cursor of a temporary FixedHeapArray points into storage that the full expression "
                                "frees");

    // The element at a proven index, for a read.  index<I>() converts to an
    // Index<N> when I < N.
    [[nodiscard]] constexpr T const& at(Index<N> index) const& noexcept { return first_()[index.raw()]; }
    T const& at(Index<N>) && = delete("an element of a temporary FixedHeapArray dangles at the end of the full "
                                      "expression");
    T const& at(Index<N>) const&& = delete("an element of a temporary FixedHeapArray dangles at the end of the full "
                                           "expression");

    // The value doors set, exchange, update, fill, copy_from and copy_window,
    // the element door with_element, and the refused frame door with_mut come
    // from the base FixedRunDoors of foundation/core/Array.h, as for a
    // FixedArray.  Each door reads the run through frame_run_ above, and one
    // element through frame_element_.
};

// The one door of a FixedHeapArray: N copies of fill at the alignment Align,
// in new storage of the allocation door.  The allocation capability comes
// first, so the allocation shows at its call.  The result is a prvalue, so
// its holder takes it with no move.  Complexity: one allocation and N copies.
template <class T, std::size_t N, std::size_t Align = alignof(T), class Marker>
    requires CanMintFixedHeapArray<T, N, Align, Marker>
[[nodiscard]] FixedHeapArray<T, N, Align> mint_fixed_heap_array(Marker /*allocation*/, T const& fill) noexcept {
    return FixedHeapArray<T, N, Align>{detail::HeapArrayDoor::key(), fill};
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
    [[nodiscard]] FixedHeapArray<T, N, Align> operator()(MintedBrand<Unkeyed> /*proof*/, Marker /*allocation*/,
                                                         T const& fill) const noexcept {
        return FixedHeapArray<T, N, Align>{detail::HeapArrayDoor::key(), fill};
    }
};

template <class T, std::size_t N, std::size_t Align = alignof(T)>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && detail::HeapArrayAlignment<T, Align>
          && DroppablePayload<T>
inline constexpr FixedHeapArrayOwner<T, N, Align> fixed_heap_array_owner{};

}  // namespace foundation::core
