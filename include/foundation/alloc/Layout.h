#pragma once

// The layout of an allocation: a count of bytes and an alignment, as one
// checked value (the layout).
//
//   Alignment                      a count of bytes that is a power of two
//   alignment_of<T>()              the alignment of the type T
//   mint_alignment(bytes)          the Alignment of bytes, or the error
//                                  alignment_not_power_of_two
//   bytes_of(alignment)            the bytes of an Alignment
//   Layout                         a count of bytes above zero at an
//                                  Alignment
//   Layout::of<T>()                the layout of one object of T
//   Layout::of_array<T, Count>()   the layout of a constant count of objects
//                                  of T
//   Layout::of_bytes<Bytes, Align>()
//                                  the layout of a constant count of bytes
//                                  at a constant alignment
//   Layout::of_array<T>(count)     the layout of count objects of T, or the
//                                  error zero_bytes or too_large
//   mint_layout(bytes, alignment)  the layout of bytes bytes at the
//                                  alignment, or an error of LayoutError
//   kMostBlockAlignment            the largest alignment of a Layout, 2 MiB
//   check_block_alignment<Align>() stops the build at a constant alignment
//                                  past it, with a text
//   Layout::of_slots(count)        the layout of a SlotCount, with no check
//   layout.bytes(), layout.alignment()
//
//   SlotCount<T, Align>            a count of slots of T that a layout at the
//                                  alignment holds, 1 to the most slots
//   SlotCount::check(raw), constant<Count>()
//                                  the count of a number or none, and of a
//                                  constant
//   BlockBytes<Align>              a SlotCount of bytes
//   SlotCount::bytes_of(count)     the bytes of the layout of the slots of a
//                                  raw count, for the release of an owner
//
//   kMaxBlockBytes                 the largest storage of a Layout, 1 TiB
//   kMostLayoutObjects<T, Align>   the most objects of T that a layout at the
//                                  alignment holds
//   ArrayLayoutShape<T, Count>, BytesLayoutShape<Bytes, Align>
//                                  the facts of a layout of two constants
//   AllocError                     why a door that can fail gave no storage
//
//   SizeClass                      one of the 64 slot sizes of the allocator
//                                  of the base, 1 to 64 (the size classes):
//                                  a structural class, so a template
//                                  argument can be a class
//   SizeClass::check(raw), constant<N>(), of_key(key)
//                                  the class of a byte or none, of a
//                                  constant, and of a key
//   class.value(), key(), row()    the number of the class, 1 to 64, its key
//                                  of 0 to 63 and its row of 1 to 64
//   slot_bytes(size_class)         the bytes of one slot of the class
//   class_of_rounded_bytes(bytes)  the class of the bytes of a layout that
//                                  are a whole count of its alignment, or
//                                  none past 2 MiB
//   rounded_bytes_of(layout)       the bytes of a layout, rounded up to a
//                                  whole count of its alignment
//   class_for(layout)              the smallest class whose slot holds the
//                                  bytes and is a whole count of the
//                                  alignment, or none past 2 MiB
//   whole_pages(bytes)             the bytes, rounded up to whole pages of the
//                                  largest base page of the platform
//   block_bytes(bytes)             the most bytes that a block of the heap
//                                  takes for so many bytes
//   shared_block_bytes(bytes, blocks)
//                                  the most bytes that a count of blocks takes
//                                  for so many bytes together
//   slab_kind_of(size_class)       the kind of the slab of the class
//   slab_slots(size_class)         the slots of one slab of the class
//   large_run_units(size_class)    the units of 64 KiB of the run of a class
//                                  with a large slab
//   bin_capacity(size_class)       the slots that the bin of a thread holds
//
// Layout
//   The allocation door of foundation/core/Heap.h takes one Layout.  So a
//   count of bytes and an alignment cannot swap at a call, and no call gives
//   the door a request that it refuses.  A Layout holds these facts:
//     - The bytes are more than zero.
//     - The alignment is a power of two, and at most kMostBlockAlignment, 2 MiB.
//       Each block of more than 2 MiB starts at a whole count of 2 MiB, so the
//       allocator of the base has no block at a larger alignment.
//     - The bytes, rounded up to a whole count of the alignment, with
//       alignment - 1 bytes more, are at most kMaxBlockBytes, the largest
//       storage that a door of the base gives.
//   The three constant doors, of<T>(), of_array<T, Count>() and
//   of_bytes<Bytes, Align>(), are consteval, and a constraint states the
//   facts.  So a constant layout runs no check at run time, and a constant
//   that breaks a fact does not compile.  A constant alignment past 2 MiB
//   stops the build with the text of check_block_alignment, at each constant
//   door, at a SlotCount and at each block of foundation/AlignedBytes.h.  The
//   two doors of the run time,
//   of_array<T>(count) and mint_layout, test the facts once, at the boundary
//   of a number, and give a Result.  So no door of the allocator tests an
//   alignment.  The last fact gives each Layout an
//   unaligned_storage(), with no check: the layout of storage at an
//   alignment of one that holds the block at its alignment.  That storage
//   holds the facts too, so a door of the allocator gets no request past
//   kMaxBlockBytes.
//
//   A Layout holds a byte_seal of foundation/ByteSeal.h.  Its copy and move
//   constructors and its destructor stay trivial, so a call passes a Layout
//   in two registers.  Its assignments are not trivial, so std::bit_cast
//   builds no Layout from bytes, and the checked lifetime start refuses it
//   (test/fixy/test_forgeable_proofs.cpp).
//
// Alignment
//   Alignment is the PowerOfTwo of foundation/core/PowerOfTwo.h over
//   std::size_t.  It passes in a register, and no number converts to it.  A
//   constant takes the consteval constructor, which stops the build at a
//   number that is no power of two, and a number of the run time takes
//   mint_alignment.  So each Alignment holds a power of two, and mint_layout
//   tests only the bytes.
//
// Fallible doors
//   The doors of foundation/core/Heap.h whose names start with try_, and the
//   try forms of the owners of the base, give a Result with an AllocError in
//   place of the end of the process.  An owner that sizes its storage from
//   data outside the program, such as a file or a peer of the network, takes
//   them.  No Layout holds storage past kMaxBlockBytes, so such a request
//   stops at the door of its layout, with too_large, and no door of the
//   allocator tests the bound.  1 TiB is the top of the ladder of the window
//   of foundation/alloc/Window.h, and the largest block of the allocators of
//   AddressSanitizer and ThreadSanitizer.  So the error of such a request is
//   the same in each build and on each host.  An owner that takes a count
//   from outside the program gives layout_too_large for a count past the
//   bound.  A request that the allocator refuses gives out_of_memory.  The
//   allocator of the base has four more reasons (foundation/alloc/TakeRefusal.h):
//     window_full          its window has no room for the layout
//     span_table_refused   the process has no address space for the table that
//                          names its blocks of more than 2 MiB
//     root_refused         the host refused a table that its first take
//                          reserves
//     heap_table_full      a live thread holds each of its heaps
//   The caller can ask again after each reason.  A refused take leaves each
//   live block as it was.  A refused take of more than 2 MiB can have unmapped
//   free spans (the refusals of foundation/alloc/Spans.h).
//
//   A release has no try form, and it gives no error.  The allocator of the
//   base gives a heap to each thread that releases a block of at most 2 MiB.
//   A thread that took no such block has none, so its first release claims
//   one.  When the host or the C library refuses a part of that heap, or the heap
//   table is full, the release goes on with no heap.  The block goes onto a list
//   of its owner, which takes no memory (foundation/alloc/ReturnedBlocks.h).  A
//   thread that holds a heap claims none.
//
// Size classes
//   Classes 1 to 8 hold 16 to 128 bytes in steps of 16.  Above 128 bytes each
//   doubling has four classes, at 5/4, 6/4, 7/4 and 2 times the doubling
//   below, to 2 MiB in class 64.  So a slot above 128 bytes holds less than a
//   quarter more than the smallest request of its class, the bound of the
//   classes of jemalloc.  Each slot is a whole count of 16 bytes, and the last
//   class of each doubling is a power of two.
//
//   The class of bytes comes from one formula with no branch and no table:
//     last = bytes - 1, top = the index of the highest bit of (last | 64),
//     class = 4 * top + ((4 * last) >> top) - 23
//   The or gives each size to 128 bytes the top 6, because the classes to
//   128 bytes lie 16 bytes apart.  Above 128 bytes, (4 * last) >> top is 4 to 7:
//   the highest bit of last and the two bits after it, which name one of the
//   four classes of the doubling.  The class rises with the bytes, and 2 MiB
//   has the class 64.  So one compare of the class refuses each larger size.
//   A branch on the size would cost a mispredict in a program that mixes the
//   sizes on its two sides.  A constant layout folds its class at compile
//   time.
//
//   Bytes that are a whole count of the alignment give the class of the
//   layout alone.  A slot of the class of such bytes is a whole count of the
//   alignment too: the slots of a doubling lie at steps of a power of two.
//   A smaller alignment divides that step.  A larger alignment leaves only
//   counts of bytes that are slots themselves.  So class_for rounds the bytes
//   up and takes their class, with no compare of the alignment.  The address
//   of each slot is a whole count of the largest power of two that divides the
//   slot: a slab starts at its unit or its chunk and holds slots alone, and a
//   run of units starts at a whole count of its step (the large runs of
//   foundation/alloc/Metadata.h).  A release
//   takes the rounded bytes and no alignment (heap_release_storage_ of
//   foundation/core/Heap.h).
//
//   The slab of a class:
//     small   one unit of 64 KiB, classes 1 to 32 (slots to 8 KiB)
//     medium  one chunk of 2 MiB, classes 33 to 52 (slots to 256 KiB)
//     large   a run of units of 64 KiB that holds one slot, classes 53 to 64
//   The bin of a thread holds 128 slots of a class to 128 bytes, then the
//   slots of 16 KiB, and at least two slots.

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/PowerOfTwo.h>
#include <foundation/core/Quantity.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>

namespace foundation::alloc {

// The largest storage of a Layout, and so the largest block of each door of
// the allocator: 1 TiB (the layout, the fallible doors).
inline constexpr std::size_t kMaxBlockBytes = std::size_t{1} << 40;

// The largest alignment of a Layout, and so of each block of the allocator:
// the 2 MiB of a huge page, where each block of more than 2 MiB starts (the
// layout).
inline constexpr std::size_t kMostBlockAlignment = ::foundation::core::kHugePageBytes.raw();

// Stops the build at a constant alignment that no block has (the layout).  The
// constant doors and the owners with a constant alignment call it, so each
// gives the one text.  Complexity: none at run time.
template <std::size_t Align>
consteval bool check_block_alignment() noexcept {
    static_assert(Align <= kMostBlockAlignment,
                  "a block has an alignment of at most 2 MiB, the start of each block of more than 2 MiB: take a "
                  "smaller alignment, or reserve pages through foundation/os/PageSource.h");
    return true;
}

// The domain of an alignment.
struct AlignmentTag final {};

// A count of bytes that is a power of two (the alignment).  A constant takes
// the consteval constructor, Alignment{64}, and a count of the run time takes
// mint_alignment.
using Alignment = ::foundation::core::PowerOfTwo<AlignmentTag, std::size_t>;

// The reason that a door of Layout refuses a request.
enum class LayoutError : std::uint8_t {
    zero_bytes,
    alignment_not_power_of_two,
    too_large,
    // The alignment is past kMostBlockAlignment.
    alignment_too_large,
};

// The reason that a door of the allocation door that can fail gives no
// storage (the fallible doors).
enum class AllocError : std::uint8_t {
    // The allocator gave no storage: the host, the overcommit policy or a
    // limit of the process refused the bytes.
    out_of_memory,
    // The window of the allocator of the base holds no free span of the
    // layout.
    window_full,
    // A count from outside the program has bytes past kMaxBlockBytes, so no
    // layout holds them, on each host.
    layout_too_large,
    // The process has no address space for the table that names the blocks of
    // more than 2 MiB (the unit table of foundation/alloc/Spans.h).
    span_table_refused,
    // The first take of the process starts the allocator of the base, and the
    // host refused one of its tables (foundation/alloc/Root.h).
    root_refused,
    // A live thread holds each heap of the allocator of the base, so a new
    // thread gets none.
    heap_table_full,
};

// A type that has a layout: a complete object type.  A reference, a
// function, void and an incomplete type have none.
template <class T>
concept LayoutType = std::is_object_v<T> && requires { sizeof(T); };

// Whether bytes bytes at the alignment step hold the facts of a layout.
// Each count at most kMaxBlockBytes rounds up with no wrap, so the test
// takes each pair of numbers.  The bound of the objects of a layout and the
// constraints of the constant doors call it at compile time.  Complexity:
// O(1).
[[nodiscard]] consteval bool holds_layout_facts(std::size_t bytes, std::size_t step) noexcept {
    if (bytes == 0 || step == 0 || (step & (step - 1)) != 0) return false;
    if (bytes > kMaxBlockBytes || step > kMaxBlockBytes) return false;
    std::size_t const rounded = (bytes + (step - 1)) & ~(step - 1);
    return rounded <= kMaxBlockBytes - (step - 1);
}

// The most objects of T at the alignment Align that a layout holds: the
// objects whose bytes, rounded up to Align, with Align - 1 bytes more, are
// at most kMaxBlockBytes.  Zero for a T or an Align that no layout holds.
// The last fact of the layout subtracts Align - 1, and the round-up then
// takes the largest multiple of Align below that.
template <LayoutType T, std::size_t Align = alignof(T)>
inline constexpr std::size_t kMostLayoutObjects =
    !holds_layout_facts(sizeof(T), Align) ? 0 : ((kMaxBlockBytes - (Align - 1)) & ~(Align - 1)) / sizeof(T);

// The facts of the layout of Count objects of T at the alignment of T: at
// least one object, and at most kMostLayoutObjects<T>.
template <class T, std::size_t Count>
concept ArrayLayoutShape = LayoutType<T> && Count >= 1 && Count <= kMostLayoutObjects<T>;

// The facts of the layout of Bytes bytes at the alignment Align.
template <std::size_t Bytes, std::size_t Align>
concept BytesLayoutShape = holds_layout_facts(Bytes, Align);

// The facts of a count of slots of T at the alignment Align: T has a layout,
// Align is a power of two of at least the alignment of T, and a layout at
// Align holds one slot at least.
template <class T, std::size_t Align>
concept SlotLayoutShape = LayoutType<T> && Align >= alignof(T) && kMostLayoutObjects<T, Align> >= 1;

// A count of slots of T at the alignment Align that a layout holds (the slot
// count).  The definition is after the Layout, whose door of_slots reads it.
template <class T, std::size_t Align = alignof(T)>
    requires SlotLayoutShape<T, Align>
class SlotCount;

template <LayoutType T>
[[nodiscard]] consteval Alignment alignment_of() noexcept {
    return Alignment{alignof(T)};
}

// The Alignment of bytes, which must be a power of two.
[[nodiscard]] constexpr ::foundation::core::Result<Alignment, LayoutError>
mint_alignment(::foundation::core::ByteCount bytes) noexcept {
    for (Alignment const alignment : ::foundation::core::mint_power_of_two<AlignmentTag>(bytes.raw())) {
        return alignment;
    }
    return ::foundation::core::err(LayoutError::alignment_not_power_of_two);
}

[[nodiscard]] constexpr ::foundation::core::ByteCount bytes_of(Alignment alignment) noexcept {
    return ::foundation::core::ByteCount{alignment.value()};
}

// A count of bytes above zero at an Alignment (the layout).
//
// A Result of a Layout names a complete Layout, so the two doors that give
// one deduce their return type, and their bodies come after the class.
class Layout {
public:
    template <LayoutType T>
    [[nodiscard]] static consteval Layout of() noexcept {
        static_assert(check_block_alignment<alignof(T)>());
        static_assert(kMostLayoutObjects<T> >= 1, "an object of T has no layout");
        return Layout{::foundation::core::ByteCount{sizeof(T)}, alignment_of<T>()};
    }

    // The layout of Count objects of T, a constant.  The bytes of the
    // objects are a whole count of the alignment of T, so they need no
    // round-up.  Complexity: none at run time.
    template <class T, std::size_t Count>
        requires ArrayLayoutShape<T, Count>
    [[nodiscard]] static consteval Layout of_array() noexcept {
        static_assert(check_block_alignment<alignof(T)>());
        return Layout{::foundation::core::ByteCount{Count * sizeof(T)}, alignment_of<T>()};
    }

    // The layout of Bytes bytes at the alignment Align, a constant.
    // Complexity: none at run time.
    template <std::size_t Bytes, std::size_t Align>
        requires BytesLayoutShape<Bytes, Align>
    [[nodiscard]] static consteval Layout of_bytes() noexcept {
        static_assert(check_block_alignment<Align>());
        return Layout{::foundation::core::ByteCount{Bytes}, Alignment{Align}};
    }

    // The layout of count objects of T, a Result<Layout, LayoutError>.  Zero
    // objects have no bytes, and a count whose bytes break the last fact of
    // the layout is too large.
    template <LayoutType T>
    [[nodiscard]] static constexpr auto of_array(::foundation::core::ElementCount count) noexcept;

    // The layout of the slots of a count at the alignment of the count: their
    // bytes, rounded up to the alignment, so storage at a large alignment
    // ends on a step of it.  The count holds the facts of the layout, so the
    // door runs no check.  Complexity: O(1).
    template <class T, std::size_t Align>
    [[nodiscard]] static constexpr Layout of_slots(SlotCount<T, Align> count) noexcept;

    constexpr Layout(Layout const&) noexcept = default;
    constexpr Layout(Layout&&) noexcept = default;
    constexpr Layout& operator=(Layout const&) noexcept = default;
    constexpr Layout& operator=(Layout&&) noexcept = default;
    ~Layout() = default;

    [[nodiscard]] constexpr ::foundation::core::ByteCount bytes() const noexcept { return bytes_; }
    [[nodiscard]] constexpr Alignment alignment() const noexcept { return alignment_; }

    // The layout of storage at an alignment of one that holds a block of this
    // layout at its alignment: the bytes rounded up to the alignment, and
    // alignment - 1 bytes more, before the first address at the alignment.
    // The last fact of the layout holds the sum, so no check runs.
    // Complexity: O(1).
    [[nodiscard]] constexpr Layout unaligned_storage() const noexcept {
        std::size_t const rounded = alignment_.align_down(bytes_.raw() + alignment_.low_mask());
        return Layout{::foundation::core::ByteCount{rounded + alignment_.low_mask()}, Alignment{std::size_t{1}}};
    }

    [[nodiscard]] constexpr bool operator==(Layout const& other) const noexcept {
        return bytes_ == other.bytes_ && alignment_ == other.alignment_;
    }

private:
    constexpr Layout(::foundation::core::ByteCount bytes, Alignment alignment) noexcept
        : bytes_{bytes}, alignment_{alignment} {}

    friend constexpr auto mint_layout(::foundation::core::ByteCount bytes, Alignment alignment) noexcept;

    ::foundation::core::ByteCount bytes_{std::size_t{0}};
    Alignment alignment_{std::size_t{1}};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The result of each door of Layout that checks a request.
using LayoutResult = ::foundation::core::Result<Layout, LayoutError>;

// A count of slots of T at the alignment Align that a layout holds: 1 to
// kMostLayoutObjects<T, Align> (the slot count).  An owner of a run of slots
// keeps its count in one, so the layout of its storage and of its release
// needs no check.  A door checks a number once, at its boundary, or takes a
// constant that a constraint holds, so no other code tests the count again.
//
// A count holds a byte_seal of foundation/ByteSeal.h, as a Layout does: its
// copy and move constructors and its destructor are trivial, so a call
// passes a count in a register, and std::bit_cast builds none.  Zero is the
// niche of an Option of a count, so such an Option is one word.
template <class T, std::size_t Align>
    requires SlotLayoutShape<T, Align>
class SlotCount final {
    static_assert(check_block_alignment<Align>());

public:
    // The most slots of a count.
    static constexpr std::size_t kMostSlots = kMostLayoutObjects<T, Align>;

    constexpr SlotCount(SlotCount const&) noexcept = default;
    constexpr SlotCount(SlotCount&&) noexcept = default;
    constexpr SlotCount& operator=(SlotCount const&) noexcept = default;
    constexpr SlotCount& operator=(SlotCount&&) noexcept = default;
    ~SlotCount() = default;

    // The count of raw slots, or none for zero and for a count past
    // kMostSlots: the boundary of a number from outside the count.  An
    // Option<SlotCount>, whose body comes after the class, because the Option
    // reads the niche of the complete class.  The compare proves the count
    // above zero, so the optimizer removes the test of the payload of the
    // Option.  Complexity: one compare.
    [[nodiscard]] static constexpr auto check(std::size_t raw) noexcept;

    // The count of the constant Count, which the constraint holds in 1 to
    // kMostSlots.  Complexity: none at run time.
    template <std::size_t Count>
        requires(Count >= 1 && Count <= kMostSlots)
    [[nodiscard]] static consteval SlotCount constant() noexcept {
        return SlotCount{Count};
    }

    [[nodiscard]] constexpr std::size_t raw() const noexcept { return count_; }
    [[nodiscard]] constexpr ::foundation::core::ElementCount elements() const noexcept {
        return ::foundation::core::ElementCount{count_};
    }

    // The bytes of the layout of count slots of T at the alignment Align: the
    // bytes of the slots, rounded up to the alignment.  An owner that keeps the
    // raw word of its slot count gives them to its release
    // (heap_release_storage_ of foundation/core/Heap.h).  The count is the count
    // of a SlotCount<T, Align>, so no step wraps, and the function checks
    // nothing.  It is a member, so no unit gives it a specialization that a gate
    // of an owner would read.  Complexity: O(1), one multiply and one round-up,
    // which folds for an alignment of T itself.
    [[nodiscard]] static constexpr ::foundation::core::ByteCount
    bytes_of(::foundation::core::ElementCount count) noexcept {
        if constexpr (sizeof(T) % Align == 0) {
            return ::foundation::core::ByteCount{count.raw() * sizeof(T)};
        } else {
            return ::foundation::core::ByteCount{(count.raw() * sizeof(T) + (Align - 1)) & ~(Align - 1)};
        }
    }

    [[nodiscard]] constexpr bool operator==(SlotCount const& other) const noexcept { return count_ == other.count_; }

    // The niche of an Option of a count (the niche protocol of
    // foundation/core/Choice.h): zero, which no count holds.  A count states
    // no list of builders: in a class template, GCC 16 gives the reflection
    // of a member of the template, not of the instance, in the type of a
    // static member, so a list names no member of the instance.
    [[nodiscard]] static constexpr SlotCount
    niche_empty(::foundation::core::niche_key<SlotCount> const& /*key*/) noexcept {
        return SlotCount{std::size_t{0}};
    }
    [[nodiscard]] constexpr bool
    is_niche_empty(::foundation::core::niche_key<SlotCount> const& /*key*/) const noexcept {
        return count_ == 0;
    }

private:
    constexpr explicit SlotCount(std::size_t count) noexcept : count_{count} {}

    std::size_t count_{1};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A count of bytes of a block at the alignment Align that a layout holds: 1
// to kMostLayoutObjects<std::uint8_t, Align>.
template <std::size_t Align>
using BlockBytes = SlotCount<std::uint8_t, Align>;

template <class T, std::size_t Align>
    requires SlotLayoutShape<T, Align>
constexpr auto SlotCount<T, Align>::check(std::size_t raw) noexcept {
    using Checked = ::foundation::core::Option<SlotCount>;
    // A raw count of zero wraps to the top of std::size_t, so one compare
    // refuses zero and each count past kMostSlots.
    if (raw - 1 >= kMostSlots) return Checked{::foundation::core::none};
    return Checked::some(SlotCount{raw});
}

template <class T, std::size_t Align>
constexpr Layout Layout::of_slots(SlotCount<T, Align> count) noexcept {
    // At most kMostSlots slots round up below kMaxBlockBytes, so no step wraps.
    return Layout{SlotCount<T, Align>::bytes_of(count.elements()), Alignment{Align}};
}

template <LayoutType T>
constexpr auto Layout::of_array(::foundation::core::ElementCount count) noexcept {
    static_assert(check_block_alignment<alignof(T)>());
    if (count.raw() == 0) return LayoutResult{::foundation::core::err(LayoutError::zero_bytes)};
    if (count.raw() > kMostLayoutObjects<T>) return LayoutResult{::foundation::core::err(LayoutError::too_large)};
    return LayoutResult{Layout{::foundation::core::ByteCount{count.raw() * sizeof(T)}, alignment_of<T>()}};
}

// The layout of bytes bytes at the alignment, a LayoutResult: the layout, or
// the first fact of the layout that the request breaks.  Each test is one
// compare, because -fharden-compares doubles a compound condition.
[[nodiscard]] constexpr auto mint_layout(::foundation::core::ByteCount bytes, Alignment alignment) noexcept {
    if (bytes.raw() == 0) return LayoutResult{::foundation::core::err(LayoutError::zero_bytes)};
    if (bytes.raw() > kMaxBlockBytes) return LayoutResult{::foundation::core::err(LayoutError::too_large)};
    if (alignment.value() > kMostBlockAlignment) {
        return LayoutResult{::foundation::core::err(LayoutError::alignment_too_large)};
    }
    // The last fact of the layout: the rounded bytes and alignment - 1 more.
    // The bytes and the alignment are each at most kMaxBlockBytes, so the
    // round-up and the subtraction do not wrap.
    std::size_t const rounded = alignment.align_down(bytes.raw() + alignment.low_mask());
    if (rounded > kMaxBlockBytes - alignment.low_mask()) {
        return LayoutResult{::foundation::core::err(LayoutError::too_large)};
    }
    return LayoutResult{Layout{bytes, alignment}};
}

// ── The size classes ───────────────────────────────────────────────────

inline constexpr std::uint8_t kSizeClassCount = 64;

// The number of a class, 1 to 64; its key, the number less one, for a set or
// a table of 64 rows; and its row, the number, in a table of 65 rows whose
// row 0 names no class.
using SizeClassNumber = ::foundation::core::Ranged<1, kSizeClassCount>;
using SizeClassKey = ::foundation::core::Index<kSizeClassCount>;
using SizeClassRow = ::foundation::core::Index<std::size_t{kSizeClassCount} + 1>;

// One of the 64 slot sizes of the allocator of the base, 1 to 64 (the size
// classes).
//
// A class is a template argument of the doors of a scope and of a LocalBlock
// (foundation/heap/HeapScope.h).  The language takes a class type as a
// template argument only when the type is structural: each data member is
// public and not mutable.  So the byte of the class, number, is public and
// const, and the seal is public too.  No code writes the byte.  The
// constructor from a number is private, and each door that calls it checks
// its number first:
//   check(raw)       tests raw against 1 to 64, and gives none for each other
//                    byte
//   constant<N>()    a constraint refuses each N outside 1 to 64 at compile
//                    time
//   of_key(key)      the key is an Index<64>, which its own doors checked,
//                    so the number key + 1 lies in 1 to 64
//   niche_empty      gives the byte 0 only to the storage of an Option, which
//                    holds the niche key and gives no payload of the empty
//                    value (the niche protocol of foundation/core/Choice.h)
// The copy constructor and the assignment copy the byte of another class.
// class_for builds its class through of_key.  A bit cast and a lifetime start
// over bytes build no class: the seal refuses both.  So each class outside
// the storage of an empty Option holds a number of 1 to 64, and value() and
// the doors that read it rely on that proof.  A record keeps the byte and
// decodes it with check.
class SizeClass final {
public:
    std::uint8_t const number;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal{};

    constexpr SizeClass(SizeClass const&) noexcept = default;
    constexpr ~SizeClass() = default;

    // The assignment builds the class of other in the place of this one,
    // because the byte is const.  The rule of [basic.life] lets each name of
    // the old object name the new one when the new object has the same type,
    // the old object is not a const complete object, and the old object is no
    // potentially-overlapping subobject.  The class is final, so no class
    // holds it as a base, and no member of type SizeClass takes
    // [[no_unique_address]].  The byte of other goes into a local first, so a
    // self-assignment reads no storage that the new object already reuses.
    // So a class stays a payload of the plain form of an Option, which
    // copies, and the copy constructor and the destructor stay trivial.
    constexpr SizeClass& operator=(SizeClass const& other) noexcept {
        std::uint8_t const held = other.number;
        ::new(static_cast<void*>(this)) SizeClass(held);
        return *this;
    }

    // The niche of an Option of a class (the niche protocol of
    // foundation/core/Choice.h): the byte zero, which no class holds.  So an
    // Option of a class is one byte, as the byte of a record is.
    [[nodiscard]] static constexpr SizeClass
    niche_empty(::foundation::core::niche_key<SizeClass> const& /*key*/) noexcept {
        return SizeClass{std::uint8_t{0}};
    }
    [[nodiscard]] constexpr bool
    is_niche_empty(::foundation::core::niche_key<SizeClass> const& /*key*/) const noexcept {
        return number == 0;
    }

    // The class of the number raw, or none for a number outside 1 to 64: the
    // decode of a byte of a record or of a key.  An Option<SizeClass>.  An
    // Option of a class reads the niche of the complete class, so the body
    // comes after the class, and the body deduces the type.  The door is a
    // template with no argument of its own: the gate of an Option of a class
    // lists the members of the class (the check of the statement of
    // foundation/core/Choice.h), and a list of members reads the type of
    // each function, but no type of a function template.  So the list that
    // the body of the door starts reads no type that the body still deduces.
    template <int = 0>
    [[nodiscard]] static constexpr auto check(std::uint8_t raw) noexcept;

    // The class of the constant Number, which the type proves in 1 to 64.
    template <std::int64_t Number>
        requires(Number >= 1 && Number <= kSizeClassCount)
    [[nodiscard]] static consteval SizeClass constant() noexcept {
        return SizeClass{static_cast<std::uint8_t>(Number)};
    }

    // The class of the key: the key plus one.
    [[nodiscard]] static constexpr SizeClass of_key(SizeClassKey key) noexcept {
        return SizeClass{::foundation::core::wrapping_narrow<std::uint8_t>(key.raw() + 1)};
    }

    // The statement that no door builds the byte zero, and the list of the
    // three builders that take a raw value (the niche protocol of
    // foundation/core/Choice.h).  check refuses zero with its compare,
    // constant<N> takes an N of 1 or more by its constraint, and of_key gives
    // the key plus one.  The check file of this header proves each of the
    // three over its whole domain.  So the storage of a full Option of a
    // class tests no payload.
    static constexpr ::foundation::core::niche_statement is_niche_empty_never_built{};
    static constexpr ::foundation::core::niche_builders<^^check, ^^constant, ^^of_key> niche_built_by{};

    // The key of the class, the number less one.  The check runs once, at the
    // door that built the class (the doors above), and the type carries the
    // proof: so the arm of another byte is unreachable, the mask of the key
    // folds, and a row costs no compare.  An Option gives no payload of its
    // empty value, so no route reaches key() on the byte 0.  The proof is the
    // fix.  The arm of the sanitizers is a test aid and no part of the proof:
    // assume_unreachable traps only under UBSan, which the preset default puts
    // on the test units alone, so a build with ASan or TSan, a build of the
    // tests, also tests the byte at each read, and a defect of a door then
    // ends the process in a library unit too.  Each take and each release
    // reads a row, and no Option folds in such a build.  So the key, the
    // number and the row come from the byte with no Option.
    [[nodiscard]] constexpr SizeClassKey key() const noexcept {
        auto const below = static_cast<std::uint8_t>(number - 1U);
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
        CRUCIBLE_FATAL_INVARIANT(below < kSizeClassCount);
#else
        if (below >= kSizeClassCount) ::foundation::core::assume_unreachable();
#endif
        return SizeClassKey::mask(below);
    }

    // The number of the class, 1 to 64.
    [[nodiscard]] constexpr SizeClassNumber value() const noexcept {
        return ::foundation::core::Ranged<0, kSizeClassCount - 1>{key()}
             + ::foundation::core::Ranged<1, 1>::constant<1>();
    }

    // The row of the class, the number.  The table has a row behind the last
    // key, so the next index never goes around.
    [[nodiscard]] constexpr SizeClassRow row() const noexcept { return SizeClassRow{key()}.next_cyclic(); }

    [[nodiscard]] friend constexpr bool operator==(SizeClass left, SizeClass right) noexcept {
        return left.number == right.number;
    }

private:
    constexpr explicit SizeClass(std::uint8_t raw) noexcept : number{raw} {}
};

template <int>
constexpr auto SizeClass::check(std::uint8_t raw) noexcept {
    using Result = ::foundation::core::Option<SizeClass>;
    if (static_cast<std::uint8_t>(raw - 1U) >= kSizeClassCount) return Result{::foundation::core::none};
    return Result::some(SizeClass{raw});
}

// The bytes of the classes 1 to 8, in steps of kSlotStepBytes.
inline constexpr std::size_t kSlotStepBytes = 16;
inline constexpr std::size_t kSmallClassBytes = 128;

// The bytes of the largest class, 64.  A larger request has no class.
inline constexpr std::size_t kLargestSlotBytes = std::size_t{2} << 20;

// The unit of a small or a large slab, and the chunk of a medium slab.
inline constexpr std::size_t kSlabUnitBytes = std::size_t{64} << 10;
inline constexpr std::size_t kSlabChunkBytes = std::size_t{2} << 20;

// The last class of each slab kind.
inline constexpr std::uint8_t kLastSmallClass = 32;
inline constexpr std::uint8_t kLastMediumClass = 52;

// The slots of a bin of a class to 128 bytes, the bytes of the slots of the
// bin of a larger class, and the fewest slots of a bin.
inline constexpr std::uint32_t kSmallBinSlots = 128;
inline constexpr std::size_t kBinBytes = std::size_t{16} << 10;
inline constexpr std::uint32_t kFewestBinSlots = 2;

// The kind of the slab of a class (the size classes).
enum class SlabKind : std::uint8_t {
    small,
    medium,
    large,
};

namespace detail {

// The bytes of one slot of the class of the number, 1 to 64, with no check:
// the formula of slot_bytes, of large_run_units and of class_for.
[[nodiscard]] constexpr std::size_t slot_bytes_of_(std::uint8_t number) noexcept {
    std::size_t const value = number;
    if (value <= kSmallClassBytes / kSlotStepBytes) return value * kSlotStepBytes;
    std::size_t const above = value - kSmallClassBytes / kSlotStepBytes - 1;
    // Four classes share each power of two, in steps of a quarter of it.
    return ((5 + (above & 3)) * (kSmallClassBytes / 4)) << (above >> 2);
}

}  // namespace detail

// The bytes of one slot of the class.  Complexity: O(1), one compare.
[[nodiscard]] constexpr ::foundation::core::ByteCount slot_bytes(SizeClass size_class) noexcept {
    return ::foundation::core::ByteCount{detail::slot_bytes_of_(size_class.number)};
}

namespace detail {

// The class of the bytes from 0 to the byte of the index last, or none for a last
// byte past the largest slot (the size classes).  The key is the number of the
// class less one, and a larger size gives a key of kSizeClassCount or more.  An
// index past 2^62 loses its two highest bits in the product, and its top alone
// makes the key too large.  The compare refuses each key of no class, so the mask
// changes no key.  Complexity: O(1), one compare.
// A caller with fewer classes gives their count, and a byte past the last one of them has no class then.
template <std::size_t Classes = kSizeClassCount>
[[nodiscard]] constexpr ::foundation::core::Option<SizeClass> class_of_last_byte_(std::size_t last) noexcept {
    static_assert(Classes != 0 && Classes <= kSizeClassCount);
    // The index of the highest bit is 63 less the count of the zeros above it, and
    // the exclusive or gives the same number in one instruction.
    auto const top = static_cast<std::size_t>(63 ^ ::foundation::core::countl_zero(last | (kSmallClassBytes / 2)));
    std::size_t const key = 4 * top + ((last << 2) >> top) - 24;
    if (key >= Classes) return ::foundation::core::none;
    return ::foundation::core::Option<SizeClass>::some(SizeClass::of_key(SizeClassKey::mask(key)));
}

// The index of the last byte of a request that is rounded up to a whole count of
// its alignment, a power of two.  The low bits of that byte are all one, so an or
// sets them, and the request needs no round.  The bytes are above zero.
// Complexity: O(1).
[[nodiscard]] constexpr std::size_t last_byte_of_request_(std::size_t bytes, std::size_t alignment) noexcept {
    return (bytes - 1) | (alignment - 1);
}

}  // namespace detail

// The class of a layout whose bytes are a whole count of its alignment, from
// the bytes alone (the size classes), or none past kLargestSlotBytes.  The
// bytes are above zero.  A release calls it with the bytes that the allocation
// rounded up, so the two name one class.  Complexity: O(1), one compare.
[[nodiscard]] constexpr ::foundation::core::Option<SizeClass>
class_of_rounded_bytes(::foundation::core::ByteCount bytes) noexcept {
    return detail::class_of_last_byte_(bytes.raw() - 1);
}

// The most bytes of a slot that the heap door asks a slab for, and the count of these
// classes.  A larger block is a large block (foundation/alloc/LargeBlocks.h), and a slab or
// a span serves it when no space does.
inline constexpr std::size_t kLargestDoorSlotBytes = std::size_t{128} << 10;
inline constexpr std::size_t kDoorClassCount = 48;

// The same class for the heap door, or none past kLargestDoorSlotBytes.  Complexity:
// O(1), one compare.
[[nodiscard]] constexpr ::foundation::core::Option<SizeClass>
door_class_of_rounded_bytes(::foundation::core::ByteCount bytes) noexcept {
    return detail::class_of_last_byte_<kDoorClassCount>(bytes.raw() - 1);
}

// The bytes of the layout, rounded up to a whole count of its alignment.  The
// facts of a layout hold the sum, so no step wraps.  Complexity: O(1).
[[nodiscard]] constexpr ::foundation::core::ByteCount rounded_bytes_of(Layout layout) noexcept {
    Alignment const alignment = layout.alignment();
    return ::foundation::core::ByteCount{alignment.align_down(layout.bytes().raw() + alignment.low_mask())};
}

// The smallest class whose slot holds the bytes of the layout and is a whole
// count of its alignment, or none for a layout past kLargestSlotBytes (the
// size classes).  A slot that holds the bytes at the alignment holds the
// rounded bytes, so it is the class of these.
// Complexity: O(1), one compare.
[[nodiscard]] constexpr ::foundation::core::Option<SizeClass> class_for(Layout layout) noexcept {
    return class_of_rounded_bytes(rounded_bytes_of(layout));
}

// The largest base page of the platform.  A kernel for aarch64 can have pages of 64 KiB.
#if defined(__aarch64__)
inline constexpr std::size_t kMostPageBytes = 65536;
#else
inline constexpr std::size_t kMostPageBytes = 4096;
#endif

// The two doors of the bytes that a storage takes, for a bound.  Each unit includes this
// header, and few ask for a bound.  So each door is a template, and only a unit that calls it
// compiles its body.

// The bytes of one storage, rounded up to whole pages.  The bytes are at most
// kMaxBlockBytes, so no step wraps.
template <std::same_as<::foundation::core::ByteCount> Bytes>
[[nodiscard]] constexpr Bytes whole_pages(Bytes bytes) noexcept {
    CRUCIBLE_FATAL_INVARIANT(bytes.raw() <= kMaxBlockBytes);
    return Bytes{(bytes.raw() + kMostPageBytes - 1) / kMostPageBytes * kMostPageBytes};
}

// The most bytes that a block of the heap takes for bytes bytes: the slot of its size
// class up to 2 MiB, and whole pages past it.  A span past 2 MiB can have more
// address space, but the block touches only its own bytes.
template <std::same_as<::foundation::core::ByteCount> Bytes>
[[nodiscard]] constexpr Bytes block_bytes(Bytes bytes) noexcept {
    if (bytes.raw() == 0) return bytes;
    if (bytes.raw() > kLargestSlotBytes) return whole_pages(bytes);
    return slot_bytes(class_of_rounded_bytes(bytes).expect("bytes up to the largest slot have a size class"));
}

// The most bytes of a block that stays for a next content of bytes bytes: the slot of the size
// class of the content up to 2 MiB, and its whole units of 2 MiB past it.  The content holds the
// whole block for its life, so a bound of a content that can start on such a block takes this
// count.  The fit of foundation/RegionMoves.h decides with it, and refuses a larger block.
template <std::same_as<::foundation::core::ByteCount> Bytes>
[[nodiscard]] constexpr Bytes kept_block_bytes(Bytes bytes) noexcept {
    if (bytes.raw() <= kLargestSlotBytes) return block_bytes(bytes);
    CRUCIBLE_FATAL_INVARIANT(bytes.raw() <= kMaxBlockBytes);
    std::size_t const unit = ::foundation::core::kHugePageBytes.raw();
    return Bytes{(bytes.raw() + unit - 1) / unit * unit};
}

// The most bytes that a block of the heap takes past the bytes that it holds: the step
// between the two largest classes.  Each other step and each page is smaller.
inline constexpr std::size_t kMostBlockWaste = kLargestSlotBytes / 8;

// The most bytes that a count of blocks takes when they hold bytes bytes together, and
// nothing tells the bytes of each one.
template <std::same_as<::foundation::core::ByteCount> Bytes>
[[nodiscard]] constexpr Bytes shared_block_bytes(Bytes bytes, ::foundation::core::ElementCount blocks) noexcept {
    CRUCIBLE_FATAL_INVARIANT(bytes.raw() <= kMaxBlockBytes && blocks.raw() <= kMaxBlockBytes / kMostBlockWaste);
    return Bytes{bytes.raw() + blocks.raw() * kMostBlockWaste};
}

[[nodiscard]] constexpr SlabKind slab_kind_of(SizeClass size_class) noexcept {
    if (size_class.number <= kLastSmallClass) return SlabKind::small;
    if (size_class.number <= kLastMediumClass) return SlabKind::medium;
    return SlabKind::large;
}

// The slots of one slab of the class: the slots of a unit, of a chunk, or one
// slot of a run of units.  Complexity: O(1), one division.
[[nodiscard]] constexpr std::uint32_t slab_slots(SizeClass size_class) noexcept {
    std::size_t const slot = slot_bytes(size_class).raw();
    switch (slab_kind_of(size_class)) {
        case SlabKind::small:
            return static_cast<std::uint32_t>(kSlabUnitBytes / slot);
        case SlabKind::medium:
            return static_cast<std::uint32_t>(kSlabChunkBytes / slot);
        case SlabKind::large:
            return 1;
        default:
            break;
    }
    ::foundation::core::unreachable();
}

// The units of 64 KiB of the run of a class with a large slab, 53 to 64: 5
// units for 320 KiB to 32 units for 2 MiB.  Each slot of such a class is a
// whole count of units.  The refill and the flush of the static library
// foundation call it, so the check is a fatal invariant, which imports no
// contract machinery.  Complexity: O(1), one shift.
[[nodiscard]] constexpr std::uint32_t large_run_units(SizeClass size_class) noexcept {
    CRUCIBLE_FATAL_INVARIANT(size_class.number > kLastMediumClass);
    // The bytes of a class are at most 2 MiB, so the count of units fits.
    return ::foundation::core::wrapping_narrow<std::uint32_t>(detail::slot_bytes_of_(size_class.number)
                                                              / kSlabUnitBytes);
}

// The slots that the bin of a thread holds for the class (the size classes).
// Complexity: O(1), one division.
[[nodiscard]] constexpr std::uint32_t bin_capacity(SizeClass size_class) noexcept {
    std::size_t const slot = slot_bytes(size_class).raw();
    if (slot <= kSmallClassBytes) return kSmallBinSlots;
    std::size_t const slots = kBinBytes / slot;
    if (slots < kFewestBinSlots) return kFewestBinSlots;
    return static_cast<std::uint32_t>(slots);
}

}  // namespace foundation::alloc
