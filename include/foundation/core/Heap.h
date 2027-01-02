#pragma once

// The allocation door of the Ref family: the one place of the base that
// takes storage from the heap and gives it back.
//
// Each owner of heap storage in the base, such as Box, the arenas and the
// owners of the Region family, states the facts of its storage and takes the typed
// door of foundation/core/Storage.h.  That door is the one caller of the raw
// functions of this header, because only it names their words (RawDoorWords).  The
// bodies are in src/foundation/os/Heap.cpp, and one file holds each call of an
// allocator.
//
// The allocator behind the door is the allocator of the base
// (foundation/alloc/AmbientBlock.h).  A build with AddressSanitizer or
// ThreadSanitizer takes the allocator of the sanitizer in its place, through
// the names of the C library, because the sanitizer sees an overflow, a use
// after a release and a race only in blocks of its own allocator.  The build
// picks the allocator from the sanitizer alone (cmake/HeapDoor.cmake).  The
// rule artifact-symbols refuses each call of the allocator of the C library
// in every other build.
//
// The door is in namespace detail, and the rule owners refuses a use of it
// outside the base and the check files.  Code outside the base gets heap
// storage only from an owner of the base, and each such owner takes the
// allocation capability Alloc of foundation/core/AllocTag.h at its mint
// (AllocationCapability).
//
// The bytes and the alignment of a request have two types, so they cannot swap
// at a call.  They come from one Layout of foundation/alloc/Layout.h, so each
// request has bytes above zero at a power of two.  The plain takes do not fail:
// a request that the allocator cannot give ends the process through fatal().
// The tree does not run where an exhausted memory of its own data can recover.
// The takes whose names start with heap_try_ can fail: they give a null
// pointer, and heap_ask_again_ then gives the AllocError.  They serve an owner
// that sizes its storage from data outside the program (the fallible doors of
// foundation/alloc/Layout.h).

// The build gives its pick of the allocator as this constant to
// src/foundation/os/Heap.cpp, which reads it before it includes this header.
// No other code may read it.  A target other than the library foundation does
// not get the constant, so a header that reads it would have two forms in one
// program, with no message.  After the poison, a use of the name does not
// compile.
#undef CRUCIBLE_HEAP_ON_HEARTH
#pragma GCC poison CRUCIBLE_HEAP_ON_HEARTH

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Zeroize.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core {

namespace detail {

// The one class that calls the raw doors (foundation/core/Storage.h).  A home owner row
// of utils/rule-table.txt keeps its definition in that header.
class StorageDoor;

// The key of the raw doors, in the types of their own arguments.  Each function below
// takes the words of a request as one of these private types, and only
// StorageDoor can name them.  So no other code calls a raw door: each owner takes its
// storage with the token of a place, and it gives back only a block that its state shows.
// ForeignBlockDoor of foundation/core/ForeignBlock.h, with a home owner row too, names the
// bytes of the one take whose block goes back by its address alone.
//
// A word of an enum passes in the register of its number, so the key costs nothing.  An
// empty class as one more argument is not free: GCC 16 gives a caller whose frame has an
// alignment of 32 bytes a second frame register for it.  The attributes alloc_size and
// alloc_align take an enum as they take a number.
class RawDoorWords final : ::foundation::NoObject<RawDoorWords> {
    friend class StorageDoor;
    friend class ForeignBlockDoor;

    enum class Bytes : std::size_t {
    };
    enum class Alignment : std::size_t {
    };
    // The first bytes of a block that its thread writes right after the take.
    enum class WrittenNow : std::size_t {
    };
    // The layout of a block that goes back, which passes in two registers as a Layout.
    // The constructor is explicit, so a layout in braces builds none with no name.
    // Only the release door reads the layout.
    class Given final {
        friend void heap_release_(void* storage, Given given) noexcept;

        ::foundation::alloc::Layout const layout_;

    public:
        constexpr explicit Given(::foundation::alloc::Layout layout) noexcept : layout_{layout} {}
    };

    // The doors name these types, so each of them is a friend.
    friend void heap_release_(void* storage, Given given) noexcept;
    friend void heap_release_storage_(void* storage, Bytes bytes) noexcept;
    friend void* heap_take_words_(Bytes bytes, Alignment alignment) noexcept;
    friend void* heap_take_zeroed_words_(Bytes bytes, Alignment alignment) noexcept;
    friend void* heap_try_take_words_(Bytes bytes, Alignment alignment) noexcept;
    friend void* heap_try_take_huge_words_(Bytes bytes, Alignment alignment, WrittenNow written_now,
                                           Block block) noexcept;
    friend void* heap_try_take_zeroed_words_(Bytes bytes, Alignment alignment) noexcept;
    friend ::foundation::core::Result<void*, ::foundation::alloc::AllocError>
    heap_ask_again_(Bytes bytes, Alignment alignment) noexcept;
    friend ::foundation::core::Result<void*, ::foundation::alloc::AllocError>
    heap_ask_again_zeroed_(Bytes bytes, Alignment alignment) noexcept;
    friend void* heap_try_take_of_address_(Bytes bytes) noexcept;
};

// Gives back the storage that a take below gave, with the same layout.
// storage must not be null.  Each object in the storage ended before the call, and the
// door writes no byte of the storage, so it carries the mark free_door of
// foundation/ByteSeal.h: the quarantine plugin reads the pointer to void of
// a call as the pointer of an operator delete, and no view of bytes.
[[= ::foundation::core::free_door{}]] void heap_release_(void* storage, RawDoorWords::Given given) noexcept;

// Gives back the storage that a take below gave,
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
// allocator at each release.  Wrong bytes name another size class or another
// kind of block.  The allocator of the base can put such a block into the bin
// of the wrong class, and a later owner of that class can write past its slot
// into the next block.  A build with AddressSanitizer or ThreadSanitizer
// compares the bytes with the size of the allocation, and different bytes end
// the process (src/foundation/os/Heap.cpp).
[[= ::foundation::core::free_door{}]] void heap_release_storage_(void* storage, RawDoorWords::Bytes bytes) noexcept;

// Words of a layout.  The bodies below take the two words of a
// Layout as two words of an integer type, because the attributes alloc_size and
// alloc_align name such parameters.  With them GCC and _FORTIFY_SOURCE know
// the size and the alignment of each block that the door gives.  StorageDoor calls
// them with the words of a Layout, so each request still comes from a
// Layout.  The bodies are in src/foundation/os/Heap.cpp.  Each body names the
// two release doors as its deallocators, so GCC accepts each of them for the
// storage of each door.
//
// The storage of the first one holds no value until the caller writes it, and the
// result is never null.
[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::returns_nonnull,
  gnu::alloc_size(1), gnu::alloc_align(2)]] void*
heap_take_words_(RawDoorWords::Bytes bytes, RawDoorWords::Alignment alignment) noexcept;

// The same storage, and each byte reads zero, at each alignment of a layout.  A
// block that comes from fresh pages of the kernel holds zero, so the allocator
// writes no byte of it: the calloc of the C library at an alignment to 16, and
// the spans of the allocator of the base.
[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::returns_nonnull,
  gnu::alloc_size(1), gnu::alloc_align(2)]] void*
heap_take_zeroed_words_(RawDoorWords::Bytes bytes, RawDoorWords::Alignment alignment) noexcept;

// The doors that can fail: the same requests,
// and a null pointer when the allocator refuses one (the fallible doors of
// foundation/alloc/Layout.h).  A layout holds no storage past kMaxBlockBytes, so
// no body tests a bound.
[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::alloc_size(1),
  gnu::alloc_align(2)]] void*
heap_try_take_words_(RawDoorWords::Bytes bytes, RawDoorWords::Alignment alignment) noexcept;

// The first one for a thread that writes the first written_now bytes right after the take and
// that can wait.  In a block of more than 2 MiB, these bytes then have huge pages where the
// host gives them, so their first writes take one page fault for each 2 MiB (the huge pages of
// a take of foundation/alloc/Spans.h).  The allocator of a sanitizer gives its plain block.
[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::alloc_size(1),
  gnu::alloc_align(2)]] void*
heap_try_take_huge_words_(RawDoorWords::Bytes bytes, RawDoorWords::Alignment alignment,
                          RawDoorWords::WrittenNow written_now, Block block) noexcept;

[[nodiscard, gnu::malloc, gnu::malloc(heap_release_, 1), gnu::malloc(heap_release_storage_, 1), gnu::alloc_size(1),
  gnu::alloc_align(2)]] void*
heap_try_take_zeroed_words_(RawDoorWords::Bytes bytes, RawDoorWords::Alignment alignment) noexcept;

// The result of a door that can fail: the storage, or the reason that the
// door gave none.
using HeapTake = ::foundation::core::Result<void*, ::foundation::alloc::AllocError>;

// Asks the allocator a second time for a request that a word door above
// refused, and gives the storage or the reason.  A pointer with the
// attributes above holds no reason, so the refused path pays for the second
// request, and the other path pays nothing.  The host can have the storage at
// the second request, and the result then holds it.
[[nodiscard, gnu::cold, gnu::noinline]] HeapTake heap_ask_again_(RawDoorWords::Bytes bytes,
                                                                 RawDoorWords::Alignment alignment) noexcept;
[[nodiscard, gnu::cold, gnu::noinline]] HeapTake heap_ask_again_zeroed_(RawDoorWords::Bytes bytes,
                                                                        RawDoorWords::Alignment alignment) noexcept;

// The two doors of a block that goes back by its address alone, for foreign code that keeps no count (the blocks of an
// address of foundation/alloc/AmbientBlock.h).  Only ForeignBlock of foundation/core/ForeignBlock.h calls them.  The
// take gives storage at 64 bytes of alignment, or a null pointer for a refusal.  Its storage goes back through the
// release here and through no other one.  The release is a free_door, and its storage is not null.
inline constexpr std::size_t kAddressBlockAlignment = 64;

[[= ::foundation::core::free_door{}]] void heap_release_address_(void* storage) noexcept;
[[nodiscard, gnu::malloc, gnu::malloc(heap_release_address_, 1), gnu::alloc_size(1),
  gnu::assume_aligned(kAddressBlockAlignment)]] void*
heap_try_take_of_address_(RawDoorWords::Bytes bytes) noexcept;
// True for the address of a block of this heap.  Foreign code can also hold blocks of another allocator.  In a build
// whose allocator is the one of the C library, each address of that library belongs to this heap.
[[nodiscard]] bool heap_holds_address_(void const* storage) noexcept;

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
