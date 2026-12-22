#pragma once

// The allocation door of the Ref family: the one place of the base that
// takes storage from the heap and gives it back.
//
// Each owner of heap storage in the base, such as Box, the arenas and the
// owners of the Region family, gets its bytes from heap_allocate_ and gives
// them back through heap_release_.  The bodies are in src/foundation/os/Heap.cpp, and they call the allocator of
// the C library.  A change of the allocator is then a change of one file,
// and the rule artifact-symbols holds each call of the allocator in that one
// member of the archive.
//
// The door is in namespace detail, and the rule owners refuses a use of it
// outside the base and the check files.  Code outside the base gets heap
// storage only from an owner of the base, and each such owner takes the
// allocation capability Alloc of foundation/core/AllocTag.h at its mint
// (AllocationCapability).
//
// The door takes one Layout of foundation/alloc/Layout.h, so a size and an
// alignment cannot swap at a call, and each request has bytes above zero at
// a power of two.  The plain door does not fail: a request that the allocator
// cannot give ends the process through fatal().  The tree does not run where
// an exhausted memory of its own data can recover.  The two doors whose
// names start with try_ can fail: they give a Result with an AllocError, for
// an owner that sizes its storage from data outside the program (the
// fallible doors of foundation/alloc/Layout.h).

#include <foundation/ByteSeal.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Zeroize.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core {

namespace detail {

// Gives back the storage that heap_allocate_ or heap_allocate_zeroed_ gave,
// with the same layout.  storage must not be null.  A Layout passes in two
// registers (the layout in foundation/alloc/Layout.h), so each door takes it
// by value.  Each object in the storage ended before the call, and the door
// writes no byte of the storage, so it carries the mark free_door of
// foundation/ByteSeal.h: the quarantine plugin reads the pointer to void of
// a call as the pointer of an operator delete, and no view of bytes.
[[= ::foundation::core::free_door{}]] void heap_release_(void* storage, ::foundation::alloc::Layout layout) noexcept;

// Gives back the storage that heap_allocate_ or heap_allocate_zeroed_ gave,
// for an owner whose state holds the raw word of its count, such as an array.
// bytes are the bytes of the layout of the allocation, rounded up to its
// alignment.  Such bytes give the size class of the layout alone, and the
// door needs no alignment (the size classes of foundation/alloc/Layout.h).
// So the owner builds no layout at its release, and it tests nothing.
// storage must not be null.  The door carries the mark free_door, as
// heap_release_ does.
//
// The bytes come from the state of the owner, which no other code writes, so
// a build with no sanitizer does not compare them with a record of the
// allocator.  Wrong bytes would name another size class or another kind of
// block.  The free of the C library reads no count.  The allocator of the
// base would put the block into the bin of the wrong class, and a later owner
// of that class could write past its slot into the next block.  A build with
// AddressSanitizer or ThreadSanitizer compares the bytes with the size of the
// allocation, and different bytes end the process
// (src/foundation/os/Heap.cpp).
[[= ::foundation::core::free_door{}]] void heap_release_storage_(void* storage,
                                                                 ::foundation::core::ByteCount bytes) noexcept;

// Gives back the storage of objects of T, as heap_release_ does.  When T
// holds a secret (HoldsSecret of foundation/core/Zeroize.h), each byte of the
// block first takes the kept clear of zeroize_storage_, so no byte of a
// secret stays in a free block.  The test is an if constexpr, so each other T
// pays nothing.  Each typed release door of the base calls it with the
// first object of the block.  The pointer turns into a pointer to void only
// at the release, as each untyped door does, and at the clear of a T that
// holds a secret.  Complexity: the release, and one memset of the block for
// a T that holds a secret.
template <class T>
CRUCIBLE_INLINE void heap_release_of_(T* first, ::foundation::alloc::Layout layout) noexcept {
    if constexpr (::foundation::core::HoldsSecret<T>) {
        ::foundation::core::detail::zeroize_storage_(static_cast<void*>(first), layout.bytes().raw());
    }
    ::foundation::core::detail::heap_release_(static_cast<void*>(first), layout);
}

// Words of a layout.  The two bodies below take the two words of a
// Layout as two numbers, because the attributes alloc_size and alloc_align
// name parameters of an integer type.  With them GCC and _FORTIFY_SOURCE know
// the size and the alignment of each block that the door gives.  Only the two
// doors that take a Layout call them, so each request still comes from a
// Layout.  The bodies are in src/foundation/os/Heap.cpp.  Each body names the
// two release doors as its deallocators, so GCC accepts each of them for the
// storage of each door.
[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::returns_nonnull,
  gnu::alloc_size(1), gnu::alloc_align(2)]] void*
heap_take_words_(std::size_t bytes, std::size_t alignment) noexcept;

[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::returns_nonnull,
  gnu::alloc_size(1), gnu::alloc_align(2)]] void*
heap_take_zeroed_words_(std::size_t bytes, std::size_t alignment) noexcept;

// The words of a layout of the two doors that can fail: the same requests,
// and a null pointer when the allocator refuses one.  Only the two doors that
// take a Layout call them.
[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::alloc_size(1),
  gnu::alloc_align(2)]] void*
heap_try_take_words_(std::size_t bytes, std::size_t alignment) noexcept;

[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::alloc_size(1),
  gnu::alloc_align(2)]] void*
heap_try_take_zeroed_words_(std::size_t bytes, std::size_t alignment) noexcept;

// The result of a door that can fail: the storage, or the reason that the
// door gave none.
using HeapTake = ::foundation::core::Result<void*, ::foundation::alloc::AllocError>;

// Asks the allocator a second time for a request that a word door above
// refused, and gives the storage or the reason.  A pointer with the
// attributes above holds no reason, so the refused path pays for the second
// request, and the other path pays nothing.  The host can have the storage at
// the second request, and the result then holds it.
[[nodiscard, gnu::cold, gnu::noinline]] HeapTake heap_ask_again_(std::size_t bytes, std::size_t alignment) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] HeapTake heap_ask_again_zeroed_(std::size_t bytes,
                                                                        std::size_t alignment) noexcept;

// Gives the storage of the layout.  The bytes hold no value until the caller
// writes them.  The result is never null.
[[nodiscard, gnu::always_inline]] inline void* heap_allocate_(::foundation::alloc::Layout layout) noexcept {
    return heap_take_words_(layout.bytes().raw(), layout.alignment().value());
}

// The layout of count slots of T, for an owner that holds a run of slots,
// such as a segment of a SegmentList.  count is above zero, and the bytes of
// the slots fit in kMaxBlockBytes, or the process ends.  Complexity: O(1).
template <class T>
[[nodiscard]] constexpr ::foundation::alloc::Layout slots_layout_(std::size_t count) noexcept {
    return ::foundation::alloc::Layout::of_array<T>(ElementCount{count})
        .expect("the slots of an owner are a layout: at least one slot, and bytes that fit");
}

// Gives the storage of the layout, and each byte reads zero.  The alignment of
// the layout is at most the alignment of the allocator of the C library, 16
// bytes, or the process ends.  heap_release_ takes the storage back with the
// same layout.  The allocator of the C library, and that of AddressSanitizer,
// take a large block from fresh pages of the kernel, which hold zero, so they
// write no byte of such a block.  The allocator of ThreadSanitizer writes each
// byte.  The result is never null.
[[nodiscard, gnu::always_inline]] inline void* heap_allocate_zeroed_(::foundation::alloc::Layout layout) noexcept {
    return heap_take_zeroed_words_(layout.bytes().raw(), layout.alignment().value());
}

// Gives the storage of the layout, or the reason that it gives none (the
// fallible doors of foundation/alloc/Layout.h).  A layout holds no storage
// past kMaxBlockBytes, so the door tests no bound.  A request that the
// allocator refuses gives the reason of the allocator, such as out_of_memory.
// The bytes hold no value until the caller writes them.  An owner that sizes
// its storage from data outside the program calls it in place of
// heap_allocate_.
[[nodiscard, gnu::always_inline]] inline HeapTake try_heap_allocate_(::foundation::alloc::Layout layout) noexcept {
    void* const storage = heap_try_take_words_(layout.bytes().raw(), layout.alignment().value());
    if (storage == nullptr) [[unlikely]] {
        return heap_ask_again_(layout.bytes().raw(), layout.alignment().value());
    }
    return HeapTake{storage};
}

// The zeroed door that can fail: the storage of the layout with zero in each
// byte, or the reason that it gives none, as try_heap_allocate_ gives it.
// The alignment of the layout is at most 16 bytes, as for
// heap_allocate_zeroed_, or the process ends: a larger alignment is a defect
// of the caller, and no size from outside the program.
[[nodiscard, gnu::always_inline]] inline HeapTake
try_heap_allocate_zeroed_(::foundation::alloc::Layout layout) noexcept {
    void* const storage = heap_try_take_zeroed_words_(layout.bytes().raw(), layout.alignment().value());
    if (storage == nullptr) [[unlikely]] {
        return heap_ask_again_zeroed_(layout.bytes().raw(), layout.alignment().value());
    }
    return HeapTake{storage};
}

// Spare storage.  An owner that holds storage past its elements, such as
// a GrowText between its count and its capacity, tells AddressSanitizer which
// slots hold no element.  heap_poison_ marks a run of bytes as not
// addressable, and heap_unpoison_ marks it as addressable again before the
// owner writes it.  A load or a store of a poisoned byte then ends the
// process with a report of AddressSanitizer, as the vectors of the C++
// library report a read past their size.  Only a build with AddressSanitizer
// has a body of the two functions, in src/foundation/os/Heap.cpp, through
// the door of foundation/os/Poison.h.  In each other build they are empty
// inline functions, so a call costs nothing.  The owner gives each run back
// to the allocation door unpoisoned.
#if defined(__SANITIZE_ADDRESS__)
void heap_poison_(void const* first, std::size_t bytes) noexcept;
void heap_unpoison_(void const* first, std::size_t bytes) noexcept;
#else
inline void heap_poison_(void const* /*first*/, std::size_t /*bytes*/) noexcept {}
inline void heap_unpoison_(void const* /*first*/, std::size_t /*bytes*/) noexcept {}
#endif

// Poisons the count slots from first (the spare storage).  A constant
// evaluation has no sanitizer, and a count of zero names no slot, so neither
// calls the door.
template <class T>
constexpr void poison_slots_(T const* first, std::size_t count) noexcept {
    if !consteval {
        if (count != 0) heap_poison_(static_cast<void const*>(first), count * sizeof(T));
    }
}

// Unpoisons the count slots from first, before the owner writes them or
// gives them back (the spare storage).
template <class T>
constexpr void unpoison_slots_(T const* first, std::size_t count) noexcept {
    if !consteval {
        if (count != 0) heap_unpoison_(static_cast<void const*>(first), count * sizeof(T));
    }
}

// The count of the slots from first to last (the spare storage).  The two
// are addresses of one run of slots, and last is the address of a slot at or
// after first, or the end of the run.  The language defines the subtraction
// of the two pointers, and each build with no AddressSanitizer does that
// subtraction.  A build with AddressSanitizer checks each subtraction and
// each order compare of two pointers (CMakeLists.txt, the pointer pair
// checks).  For two addresses at most 2048 bytes apart, its runtime reads
// each poisoned byte between them as the edge of an object.  The spare slots
// of an owner hold poison, so the pointer form there ends the process with a
// false report of an invalid pointer pair.  In such a build the door
// subtracts the two addresses as numbers, which the runtime does not check.
// An owner takes each count over slots that can hold poison from this door.
// A constant evaluation has no number of an address and no sanitizer, so it
// subtracts the pointers in each build.
template <class T>
[[nodiscard]] constexpr std::size_t slots_between_(T const* first, T const* last) noexcept {
#if defined(__SANITIZE_ADDRESS__)
    if !consteval {
        return (__builtin_bit_cast(std::uintptr_t, last) - __builtin_bit_cast(std::uintptr_t, first)) / sizeof(T);
    }
#endif
    return static_cast<std::size_t>(last - first);
}

}  // namespace detail

}  // namespace foundation::core
