// The compile-time checks of foundation/alloc/Layout.h.

#include <foundation/alloc/Layout.h>

#include <foundation/Lifetime.h>
#include <foundation/core/Compare.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::alloc {

namespace layout_check {

struct alignas(64) LineSized {
    std::uint8_t first = 0;
};

struct Incomplete;

template <class T>
concept HasLayout = requires { Layout::of<T>(); };

template <class T, std::size_t Count>
concept HasArrayLayout = requires { Layout::of_array<T, Count>(); };

template <std::size_t Bytes, std::size_t Align>
concept HasBytesLayout = requires { Layout::of_bytes<Bytes, Align>(); };

}  // namespace layout_check

// The layout of each scalar type is its size and its alignment.
static_assert(Layout::of<std::uint8_t>().bytes().raw() == 1);
static_assert(Layout::of<std::uint8_t>().alignment() == Alignment{1});
static_assert(Layout::of<std::uint16_t>().bytes().raw() == 2);
static_assert(Layout::of<std::uint32_t>().bytes().raw() == 4);
static_assert(Layout::of<std::uint64_t>().bytes().raw() == 8);
static_assert(Layout::of<std::uint64_t>().alignment() == Alignment{8});
static_assert(Layout::of<double>().alignment() == alignment_of<double>());
static_assert(Layout::of<void*>().bytes().raw() == sizeof(void*));

// An over-aligned type has the layout of its alignment.
static_assert(Layout::of<layout_check::LineSized>().bytes().raw() == 64);
static_assert(Layout::of<layout_check::LineSized>().alignment() == Alignment{64});
static_assert(bytes_of(alignment_of<layout_check::LineSized>()).raw() == 64);

// An incomplete type, a reference, a function and void have no layout.
static_assert(!layout_check::HasLayout<layout_check::Incomplete>);
static_assert(!layout_check::HasLayout<int&>);
static_assert(!layout_check::HasLayout<void>);
static_assert(!layout_check::HasLayout<void()>);

// The array door counts the bytes of each element, and refuses no element
// and a count past the bound of a layout.
static_assert(Layout::of_array<std::uint32_t>(core::ElementCount{3}).is_ok());
static_assert(Layout::of_array<std::uint32_t>(core::ElementCount{3}).value_or(Layout::of<std::uint8_t>()).bytes().raw()
              == 12);
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{0}).is_err());
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{kMaxBlockBytes / 8}).is_err());
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{kMaxBlockBytes / 8 - 1}).is_ok());
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{~std::size_t{0}}).is_err());

// The alignment door takes only a power of two.
static_assert(mint_alignment(core::ByteCount{16}).is_ok());
static_assert(mint_alignment(core::ByteCount{0}).is_err());
static_assert(mint_alignment(core::ByteCount{24}).is_err());

// The run-time door refuses zero bytes, an alignment that is not a power of
// two, and bytes or an alignment past the bound.  A count near the top of
// std::size_t gets too_large with no wrap.
static_assert(mint_layout(core::ByteCount{24}, Alignment{8}).is_ok());
static_assert(mint_layout(core::ByteCount{0}, Alignment{8}).is_err());
static_assert(mint_alignment(core::ByteCount{12}).is_err());
static_assert(mint_alignment(core::ByteCount{0}).is_err());
static_assert(mint_layout(core::ByteCount{kMaxBlockBytes}, Alignment{1}).is_ok());
static_assert(mint_layout(core::ByteCount{kMaxBlockBytes + 1}, Alignment{1}).is_err());
static_assert(mint_layout(core::ByteCount{kMaxBlockBytes}, Alignment{64}).is_err());
static_assert(mint_layout(core::ByteCount{~std::size_t{0}}, Alignment{1}).is_err());
static_assert(mint_layout(core::ByteCount{~std::size_t{0} - 4096}, Alignment{4096}).is_err());
static_assert(mint_layout(core::ByteCount{1}, Alignment{std::size_t{1} << 63}).is_err());

// An alignment is at most 2 MiB, where each block of more than 2 MiB starts.
// The run-time door gives an error of its own past it.  The fixtures of a
// constant alignment past it read the text of check_block_alignment.
static_assert(kMostBlockAlignment == kLargestSlotBytes && kMostBlockAlignment == std::size_t{2} << 20);
static_assert(check_block_alignment<1>() && check_block_alignment<kMostBlockAlignment>());
static_assert(mint_layout(core::ByteCount{1}, Alignment{kMostBlockAlignment}).is_ok());
static_assert(mint_layout(core::ByteCount{1}, Alignment{2 * kMostBlockAlignment}).is_err_and([](LayoutError error) {
    return error == LayoutError::alignment_too_large;
}));
static_assert(mint_layout(core::ByteCount{1}, Alignment{kMaxBlockBytes}).is_err());

// The last fact of the layout counts the alignment - 1 bytes of the unaligned
// storage, so the largest layout at 64 bytes leaves room for them.
static_assert(mint_layout(core::ByteCount{kMaxBlockBytes - 127}, Alignment{64}).is_ok());
static_assert(mint_layout(core::ByteCount{kMaxBlockBytes - 64}, Alignment{64}).is_ok());
static_assert(mint_layout(core::ByteCount{kMaxBlockBytes - 63}, Alignment{64}).is_err());
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{(kMaxBlockBytes - 7) / 8}).is_ok());
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{(kMaxBlockBytes - 7) / 8 + 1}).is_err());

// The largest storage of a layout is 1 TiB, and the unaligned storage of each
// layout is a layout too, so no door of the allocator gets a request past it.
// The error of a door that can fail is one byte (the fallible doors).
static_assert(kMaxBlockBytes == std::size_t{1} << 40);
static_assert(mint_layout(core::ByteCount{kMaxBlockBytes - 4096}, Alignment{4096})
                  .expect("the largest layout at a page")
                  .unaligned_storage()
                  .bytes()
                  .raw()
              == kMaxBlockBytes - 1);
static_assert(sizeof(AllocError) == 1 && std::is_scoped_enum_v<AllocError>);

// The most objects of a layout: the objects whose bytes, rounded up to the
// alignment, leave room for alignment - 1 bytes more below the bound.  An
// alignment whose storage passes the bound holds none.
static_assert(kMostLayoutObjects<std::uint8_t> == kMaxBlockBytes);
static_assert(kMostLayoutObjects<std::uint64_t> == kMaxBlockBytes / 8 - 1);
static_assert(kMostLayoutObjects<layout_check::LineSized> == kMaxBlockBytes / 64 - 1);
static_assert(kMostLayoutObjects<std::uint8_t, 4096> == kMaxBlockBytes - 4096);
static_assert(kMostLayoutObjects<std::uint64_t, 4096> == (kMaxBlockBytes - 4096) / 8);
static_assert(kMostLayoutObjects<std::uint8_t, kMaxBlockBytes> == 0);
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{kMostLayoutObjects<std::uint64_t>}).is_ok());
static_assert(Layout::of_array<std::uint64_t>(core::ElementCount{kMostLayoutObjects<std::uint64_t> + 1}).is_err());

// The constant doors run no check at run time: a consteval door gives the
// same layout as the door of the run time, and a constant that breaks a fact
// of the layout does not satisfy the constraint of the door.
static_assert(Layout::of_array<std::uint32_t, 3>()
              == Layout::of_array<std::uint32_t>(core::ElementCount{3}).expect("three words"));
static_assert(Layout::of_array<layout_check::LineSized, 2>().bytes().raw() == 128);
static_assert(Layout::of_array<layout_check::LineSized, 2>().alignment() == Alignment{64});
static_assert(Layout::of_array<std::uint64_t, kMostLayoutObjects<std::uint64_t>>().bytes().raw() == kMaxBlockBytes - 8);
static_assert(Layout::of_bytes<24, 8>() == mint_layout(core::ByteCount{24}, Alignment{8}).expect("24 bytes"));
static_assert(Layout::of_bytes<1000, 256>().unaligned_storage().bytes().raw() == 1024 + 255);
static_assert(Layout::of_bytes<kMaxBlockBytes, 1>().bytes().raw() == kMaxBlockBytes);
static_assert(layout_check::HasArrayLayout<std::uint64_t, 1>);
static_assert(!layout_check::HasArrayLayout<std::uint64_t, 0>);
static_assert(!layout_check::HasArrayLayout<std::uint64_t, kMostLayoutObjects<std::uint64_t> + 1>);
static_assert(!layout_check::HasArrayLayout<layout_check::Incomplete, 1>);
static_assert(layout_check::HasBytesLayout<1, 1>);
static_assert(!layout_check::HasBytesLayout<0, 8>);
static_assert(!layout_check::HasBytesLayout<8, 0>);
static_assert(!layout_check::HasBytesLayout<8, 12>);
static_assert(!layout_check::HasBytesLayout<kMaxBlockBytes + 1, 1>);
static_assert(!layout_check::HasBytesLayout<kMaxBlockBytes, 64>);
static_assert(!layout_check::HasBytesLayout<1, kMaxBlockBytes>);
static_assert(!layout_check::HasBytesLayout<~std::size_t{0}, 1>);
static_assert(!layout_check::HasBytesLayout<1, std::size_t{1} << 63>);
static_assert(ArrayLayoutShape<std::uint64_t, 4> && BytesLayoutShape<4096, 4096>);

// The unaligned storage of a layout holds its bytes rounded up to the
// alignment and alignment - 1 bytes more, at an alignment of one.
static_assert(mint_layout(core::ByteCount{1000}, Alignment{256})
                  .expect("a check gives a layout")
                  .unaligned_storage()
                  .bytes()
                  .raw()
              == 1024 + 255);
static_assert(Layout::of<std::uint64_t>().unaligned_storage().bytes().raw() == 15);
static_assert(Layout::of<std::uint64_t>().unaligned_storage().alignment() == Alignment{1});
static_assert(Layout::of<std::uint8_t>().unaligned_storage() == Layout::of<std::uint8_t>());

// No number converts to an Alignment or to a Layout, and only the doors make
// a Layout.  A Layout holds a byte_seal: its copy and move constructors and
// its destructor are trivial, so a call passes it in registers, and its
// assignments are not, so std::bit_cast builds none and the checked lifetime
// start refuses it.
static_assert(!std::is_convertible_v<std::size_t, Alignment>);
static_assert(!std::is_constructible_v<Layout, std::size_t, std::size_t>);
static_assert(!std::is_constructible_v<Layout, core::ByteCount, Alignment>);
static_assert(!std::is_default_constructible_v<Layout>);
static_assert(sizeof(Layout) == 2 * sizeof(std::size_t));
static_assert(std::is_trivially_copy_constructible_v<Layout>);
static_assert(std::is_trivially_move_constructible_v<Layout>);
static_assert(std::is_trivially_destructible_v<Layout>);
static_assert(!std::is_trivially_copyable_v<Layout>);
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<Layout>);

// ── The slot counts ────────────────────────────────────────────────────

namespace layout_check {

using Words = SlotCount<std::uint64_t>;
using Lines = SlotCount<LineSized>;
using PagedBytes = BlockBytes<4096>;

template <class T, std::size_t Align>
concept HasSlotCount = requires { typename SlotCount<T, Align>; };

template <class Count, std::size_t Value>
concept BuildsConstantCount = requires { Count::template constant<Value>(); };

// The count of a constant, through the door of the run time.
[[nodiscard]] consteval std::size_t raw_of_check(std::size_t raw) {
    return Words::check(raw).expect("a check names a count").raw();
}

}  // namespace layout_check

// A count holds 1 to the most slots of a layout of its type at its alignment.
// The door of the run time refuses zero and each count past that, with one
// compare, and a constant past it does not satisfy the constraint of the
// constant door.
static_assert(layout_check::Words::kMostSlots == kMostLayoutObjects<std::uint64_t>);
static_assert(layout_check::PagedBytes::kMostSlots == kMaxBlockBytes - 4096);
static_assert(layout_check::Words::check(0).is_none());
static_assert(layout_check::Words::check(1).is_some());
static_assert(layout_check::raw_of_check(3) == 3);
static_assert(layout_check::raw_of_check(layout_check::Words::kMostSlots) == layout_check::Words::kMostSlots);
static_assert(layout_check::Words::check(layout_check::Words::kMostSlots + 1).is_none());
static_assert(layout_check::Words::check(~std::size_t{0}).is_none());
static_assert(layout_check::Words::constant<3>().raw() == 3);
static_assert(layout_check::Words::constant<3>().elements() == core::ElementCount{3});
static_assert(layout_check::Words::constant<3>() == layout_check::Words::check(3).expect("three words"));
static_assert(layout_check::BuildsConstantCount<layout_check::Words, 1>);
static_assert(!layout_check::BuildsConstantCount<layout_check::Words, 0>);
static_assert(!layout_check::BuildsConstantCount<layout_check::Words, layout_check::Words::kMostSlots + 1>);
static_assert(layout_check::BuildsConstantCount<layout_check::PagedBytes, kMaxBlockBytes - 4096>);
static_assert(!layout_check::BuildsConstantCount<layout_check::PagedBytes, kMaxBlockBytes - 4095>);

// A count of a type that has no layout, of an alignment below the alignment
// of its type, and of an alignment whose storage passes the bound names no
// type.
static_assert(layout_check::HasSlotCount<std::uint64_t, 8>);
static_assert(layout_check::HasSlotCount<std::uint64_t, 4096>);
static_assert(!layout_check::HasSlotCount<std::uint64_t, 4>);
static_assert(!layout_check::HasSlotCount<layout_check::Incomplete, 8>);
static_assert(!layout_check::HasSlotCount<std::uint8_t, kMaxBlockBytes>);

// The layout of a count runs no check: it is the layout of the array of its
// slots, rounded up to the alignment of the count.
static_assert(Layout::of_slots(layout_check::Words::constant<3>()) == Layout::of_array<std::uint64_t, 3>());
static_assert(Layout::of_slots(layout_check::Lines::constant<2>()) == Layout::of_array<layout_check::LineSized, 2>());
static_assert(Layout::of_slots(BlockBytes<64>::constant<100>()) == Layout::of_bytes<128, 64>());
static_assert(Layout::of_slots(layout_check::PagedBytes::constant<1>()) == Layout::of_bytes<4096, 4096>());
static_assert(Layout::of_slots(layout_check::Words::constant<layout_check::Words::kMostSlots>())
              == Layout::of_array<std::uint64_t, kMostLayoutObjects<std::uint64_t>>());
static_assert(Layout::of_slots(layout_check::PagedBytes::constant<kMaxBlockBytes - 4096>()).unaligned_storage()
              == Layout::of_bytes<kMaxBlockBytes - 1, 1>());

// A count is one word, and an Option of a count takes the niche of zero, so
// it is one word too.  No number converts to a count, and no code builds one
// from nothing.  A count holds a byte_seal, so its copy and move constructors
// and its destructor are trivial, and std::bit_cast builds none.
static_assert(sizeof(layout_check::Words) == sizeof(std::size_t));
static_assert(sizeof(core::Option<layout_check::Words>) == sizeof(std::size_t));
static_assert(!std::is_constructible_v<layout_check::Words, std::size_t>);
static_assert(!std::is_convertible_v<std::size_t, layout_check::Words>);
static_assert(!std::is_default_constructible_v<layout_check::Words>);
static_assert(!std::is_assignable_v<layout_check::Words&, std::size_t>);
static_assert(std::is_trivially_copy_constructible_v<layout_check::Words>);
static_assert(std::is_trivially_move_constructible_v<layout_check::Words>);
static_assert(std::is_trivially_destructible_v<layout_check::Words>);
static_assert(!std::is_trivially_copyable_v<layout_check::Words>);
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<layout_check::Words>);
static_assert(std::is_same_v<layout_check::PagedBytes, SlotCount<std::uint8_t, 4096>>);

// ── The size classes ───────────────────────────────────────────────────

namespace layout_check {

[[nodiscard]] consteval SizeClass class_at(std::uint8_t value) {
    return SizeClass::check(value).expect("a check names a class of 1 to 64");
}

[[nodiscard]] consteval std::size_t slot_at(std::uint8_t value) { return slot_bytes(class_at(value)).raw(); }

// The number of the class of a layout of bytes at the alignment, or 0 for
// none.
[[nodiscard]] consteval std::uint8_t class_value_for(std::size_t bytes, std::size_t alignment) {
    core::Option<SizeClass> const found =
        class_for(mint_layout(core::ByteCount{bytes}, Alignment{alignment}).expect("a check gives a layout"));
    for (SizeClass const size_class : found) {
        return size_class.number;
    }
    return 0;
}

// Each class holds its slot and not one byte more, and the next class takes
// the next byte.  The slots rise, each is a whole count of 16 bytes, and the
// slot of a class above 128 bytes is less than 5/4 of the smallest request
// of the class.  Complexity: O(64).
[[nodiscard]] consteval bool classes_hold_their_bounds() {
    for (std::uint8_t value = 1; value <= kSizeClassCount; ++value) {
        std::size_t const slot = slot_at(value);
        if (slot % kSlotStepBytes != 0) return false;
        if (class_value_for(slot, 1) != value) return false;
        if (value < kSizeClassCount && class_value_for(slot + 1, 1) != value + 1) return false;
        if (value == 1) continue;
        std::size_t const smallest = slot_at(static_cast<std::uint8_t>(value - 1)) + 1;
        if (class_value_for(smallest, 1) != value) return false;
        if (slot <= kSmallClassBytes) continue;
        if (slot * 4 >= smallest * 5) return false;
    }
    return true;
}

// The slot of each class above 128 bytes is 5 to 8 quarters of a power of two from
// 128 bytes on.  A quarter of 128 is the whole number 32, so the formula of the slot
// takes the quarter first and loses no bit.  The slot of the last class is 2 MiB, so
// no shift passes the word.  Complexity: O(64).
[[nodiscard]] consteval bool slots_are_quarters_of_a_power() {
    static_assert(kSmallClassBytes % 4 == 0);
    constexpr std::uint8_t kFirst{kSmallClassBytes / kSlotStepBytes + 1};
    for (std::uint8_t value = kFirst; value <= kSizeClassCount; ++value) {
        std::size_t const above = std::size_t{value} - kFirst;
        std::size_t const power = kSmallClassBytes << (above / 4);
        if (slot_at(value) != power * (5 + above % 4) / 4) return false;
    }
    return true;
}

// For each alignment from 1 byte to 2 MiB and each class bound, the slot of
// class_for holds the bytes and is a whole count of the alignment, and the
// class below it does not hold both.  Complexity: O(22 * 64).
[[nodiscard]] consteval bool classes_hold_each_alignment() {
    for (std::size_t alignment = 1; alignment <= kLargestSlotBytes; alignment *= 2) {
        for (std::uint8_t value = 1; value <= kSizeClassCount; ++value) {
            std::size_t const bytes = slot_at(value);
            std::uint8_t const found = class_value_for(bytes, alignment);
            if (found == 0) return false;
            std::size_t const slot = slot_at(found);
            if (slot < bytes || slot % alignment != 0) return false;
            if (found == 1) continue;
            std::size_t const below = slot_at(static_cast<std::uint8_t>(found - 1));
            if (below >= bytes && below % alignment == 0) return false;
        }
    }
    return true;
}

// No size past 2 MiB has a class: for each doubling to the largest size of 64
// bits, the first size, the middle and the last size of the doubling.
// Complexity: O(43).
[[nodiscard]] consteval bool larger_sizes_have_no_class() {
    for (std::size_t from = kLargestSlotBytes; from != 0; from *= 2) {
        if (class_of_rounded_bytes(core::ByteCount{from | 1}).is_some()) return false;
        if (class_of_rounded_bytes(core::ByteCount{from | (from >> 1)}).is_some()) return false;
        if (class_of_rounded_bytes(core::ByteCount{from | (from - 1)}).is_some()) return false;
    }
    return true;
}

}  // namespace layout_check

static_assert(slot_bytes(SizeClass::constant<1>()).raw() == 16);
static_assert(slot_bytes(SizeClass::constant<8>()).raw() == 128);
static_assert(slot_bytes(SizeClass::constant<9>()).raw() == 160);
static_assert(slot_bytes(SizeClass::constant<12>()).raw() == 256);
static_assert(slot_bytes(SizeClass::constant<32>()).raw() == 8192);
static_assert(slot_bytes(SizeClass::constant<52>()).raw() == 256 * 1024);
static_assert(slot_bytes(SizeClass::constant<64>()).raw() == kLargestSlotBytes);
static_assert(layout_check::slots_are_quarters_of_a_power());
static_assert(layout_check::classes_hold_their_bounds());
static_assert(layout_check::classes_hold_each_alignment());

// A request past the largest class has no class.  One byte at the largest
// alignment has the largest class, so each alignment of a layout has one.
static_assert(layout_check::larger_sizes_have_no_class());
static_assert(layout_check::class_value_for(kLargestSlotBytes + 1, 1) == 0);
static_assert(layout_check::class_value_for(1, kMostBlockAlignment) == kSizeClassCount);

// The heap door has the first classes, up to the one of its largest slot.  Each of them is the class of the slab heap.
static_assert(slot_bytes(SizeClass::constant<kDoorClassCount>()).raw() == kLargestDoorSlotBytes);
static_assert(door_class_of_rounded_bytes(core::ByteCount{kLargestDoorSlotBytes})
              == class_of_rounded_bytes(core::ByteCount{kLargestDoorSlotBytes}));
static_assert(door_class_of_rounded_bytes(core::ByteCount{1}) == class_of_rounded_bytes(core::ByteCount{1}));
static_assert(door_class_of_rounded_bytes(core::ByteCount{kLargestDoorSlotBytes + 1}).is_none());
static_assert(door_class_of_rounded_bytes(core::ByteCount{~std::uint64_t{0}}).is_none());
static_assert(layout_check::class_value_for(1, 1) == 1);
static_assert(layout_check::class_value_for(1, 64) == 4);

// Each door refuses 0 and 65.  constant refuses them at compile time, the
// decode gives none, of_key takes only an Index<64>, whose own doors refuse
// the key of 65, and no number converts or assigns to a class.
template <std::int64_t Number>
concept BuildsConstantClass = requires { SizeClass::constant<Number>(); };
static_assert(!BuildsConstantClass<0> && !BuildsConstantClass<65> && !BuildsConstantClass<-1>);
static_assert(BuildsConstantClass<1> && BuildsConstantClass<64>);
static_assert(SizeClass::check(0).is_none() && SizeClass::check(65).is_none());
static_assert(SizeClassKey::check(64).is_none() && !std::is_constructible_v<SizeClassKey, std::uint8_t>);
static_assert(SizeClass::of_key(SizeClassKey::check(0).expect("a key")).number == 1);
static_assert(SizeClass::of_key(SizeClassKey::check(63).expect("a key")).number == 64);
static_assert(!std::is_assignable_v<SizeClass&, std::uint8_t> && !std::is_convertible_v<std::uint8_t, SizeClass>);
static_assert([] consteval {
    for (std::uint32_t raw = 0; raw <= 255; ++raw) {
        bool const is_class = raw >= 1 && raw <= kSizeClassCount;
        if (SizeClass::check(core::wrapping_narrow<std::uint8_t>(raw)).is_some() != is_class) return false;
    }
    return true;
}());

// The decode of a byte gives the classes 1 to 64 and no other, and the key and
// the row of a class are its number less one and its number.
static_assert(SizeClass::check(0).is_none() && SizeClass::check(65).is_none() && SizeClass::check(255).is_none());
static_assert(SizeClass::check(1).is_some() && SizeClass::check(64).is_some());
static_assert(SizeClass::constant<1>().key().raw() == 0 && SizeClass::constant<64>().key().raw() == 63);
static_assert(SizeClass::constant<1>().row().raw() == 1 && SizeClass::constant<64>().row().raw() == 64);
static_assert(SizeClass::of_key(SizeClass::constant<17>().key()) == SizeClass::constant<17>());

// A class is a template argument, one byte, and its Option is one byte with
// the niche zero.  The byte is const and the seal refuses a bit cast, so no
// number past 64 becomes a class, and the assignment builds the other class
// in place.
template <SizeClass Class>
struct ClassArgument final {
    static constexpr std::uint8_t number = Class.number;
};
static_assert(ClassArgument<SizeClass::constant<9>()>::number == 9);
static_assert(sizeof(SizeClass) == 1 && sizeof(core::Option<SizeClass>) == 1);
static_assert(!std::is_trivially_copyable_v<SizeClass> && !std::is_aggregate_v<SizeClass>);
static_assert(!std::is_constructible_v<SizeClass, std::uint8_t> && !std::is_default_constructible_v<SizeClass>);
static_assert(std::is_nothrow_copy_assignable_v<SizeClass> && std::is_final_v<SizeClass>);
static_assert(std::is_trivially_copy_constructible_v<SizeClass> && std::is_trivially_destructible_v<SizeClass>);
static_assert([] consteval {
    SizeClass held = SizeClass::constant<3>();
    held = SizeClass::constant<40>();
    return held.number;
}() == 40);
// A self-assignment keeps the class: the byte goes into a local before the
// class is built again.
static_assert([] consteval {
    SizeClass held = SizeClass::constant<11>();
    SizeClass const& same = held;
    held = same;
    return held.number;
}() == 11);

// An Option of a class is the niche form: one byte, whose empty value no
// class of 1 to 64 holds, so the empty value is the byte 0 of is_niche_empty.
static_assert(core::detail::option_form_of<SizeClass> == core::detail::OptionForm::niche);
static_assert(core::detail::NicheRead<SizeClass>::holds_its_empty());
static_assert([] consteval {
    for (SizeClassKey const key : core::IndexRange<kSizeClassCount>{}) {
        if (core::detail::NicheRead<SizeClass>::holds_empty(SizeClass::of_key(key))) return false;
    }
    return true;
}());
static_assert(core::Option<SizeClass>{core::none}.is_none() && core::Option<SizeClass>{}.is_none());

// The niche of a class states that no door builds the byte zero, and it
// lists the three builders that take a raw value (the list of builders of
// foundation/core/Choice.h).  The gate holds the checks of the statement, so
// the storage of a full Option tests no class.  Each builder refuses the
// byte zero over its whole domain: check over each byte, of_key over each
// key above, and constant over each number that its constraint takes.
static_assert(core::detail::NicheRead<SizeClass>::is_empty_never_built());
static_assert(core::detail::CheckedStatement<SizeClass>);
static_assert([] consteval {
    for (std::uint32_t raw = 0; raw <= 255; ++raw) {
        for (SizeClass const built : SizeClass::check(core::wrapping_narrow<std::uint8_t>(raw))) {
            if (core::detail::NicheRead<SizeClass>::holds_empty(built)) return false;
        }
    }
    return true;
}());
static_assert([]<std::size_t... Offsets>(std::index_sequence<Offsets...>) consteval {
    return (... && !core::detail::NicheRead<SizeClass>::holds_empty(SizeClass::constant<Offsets + 1>()));
}(std::make_index_sequence<kSizeClassCount>{}));

// The slabs and the bins of the classes at the bounds of each kind.
static_assert(slab_kind_of(SizeClass::constant<32>()) == SlabKind::small);
static_assert(slab_kind_of(SizeClass::constant<33>()) == SlabKind::medium);
static_assert(slab_kind_of(SizeClass::constant<52>()) == SlabKind::medium);
static_assert(slab_kind_of(SizeClass::constant<53>()) == SlabKind::large);
static_assert(slab_slots(SizeClass::constant<1>()) == 4096);
static_assert(slab_slots(SizeClass::constant<32>()) == 8);
static_assert(slab_slots(SizeClass::constant<33>()) == 204);
static_assert(slab_slots(SizeClass::constant<52>()) == 8);
static_assert(slab_slots(SizeClass::constant<64>()) == 1);
static_assert(bin_capacity(SizeClass::constant<8>()) == 128);
static_assert(bin_capacity(SizeClass::constant<12>()) == 64);
static_assert(bin_capacity(SizeClass::constant<32>()) == 2);
static_assert(bin_capacity(SizeClass::constant<64>()) == 2);

// The run of each large class is a whole count of units: 5 units for 320 KiB
// in the class 53, 8 for 512 KiB in the class 56, 16 for 1 MiB in the class
// 60, and the 32 units of a chunk in the class 64.
static_assert(large_run_units(SizeClass::constant<53>()) == 5 && large_run_units(SizeClass::constant<56>()) == 8);
static_assert(large_run_units(SizeClass::constant<60>()) == 16 && large_run_units(SizeClass::constant<64>()) == 32);
static_assert([] consteval {
    for (std::uint8_t value = kLastMediumClass + 1; value <= kSizeClassCount; ++value) {
        SizeClass const size_class = layout_check::class_at(value);
        if (slot_bytes(size_class).raw() != std::size_t{large_run_units(size_class)} * kSlabUnitBytes) return false;
    }
    return true;
}());

// The bytes that a storage takes: whole pages, and the slot of a block of the heap.  896 bytes
// hold 800, and 4,096 bytes hold 4,000.  Past 2 MiB a block takes whole pages.
constexpr core::ByteCount bytes_of(std::size_t bytes) noexcept { return core::ByteCount{bytes}; }
static_assert(whole_pages(bytes_of(0)).raw() == 0 && whole_pages(bytes_of(1)).raw() == kMostPageBytes);
static_assert(whole_pages(bytes_of(kMostPageBytes)).raw() == kMostPageBytes);
static_assert(block_bytes(bytes_of(0)).raw() == 0 && block_bytes(bytes_of(1)).raw() == 16);
static_assert(block_bytes(bytes_of(800)).raw() == 896 && block_bytes(bytes_of(4000)).raw() == 4096);
static_assert(block_bytes(bytes_of(kLargestSlotBytes)).raw() == kLargestSlotBytes);
static_assert(block_bytes(bytes_of(kLargestSlotBytes + 1)).raw() == kLargestSlotBytes + kMostPageBytes);

// A block that stays for a next content has the slot of the class of this content, or its units
// of 2 MiB.  So the largest content of a class and the smallest one have the same count.
static_assert(kept_block_bytes(bytes_of(0)).raw() == 0 && kept_block_bytes(bytes_of(800)).raw() == 896);
static_assert(kept_block_bytes(bytes_of(769)) == kept_block_bytes(bytes_of(896)));
static_assert(kept_block_bytes(bytes_of(kLargestSlotBytes)).raw() == kLargestSlotBytes);
static_assert(kept_block_bytes(bytes_of(kLargestSlotBytes + 1)).raw() == std::size_t{4} << 20);
static_assert(kept_block_bytes(bytes_of(std::size_t{4} << 20)).raw() == std::size_t{4} << 20);

// The smallest bytes of a class waste the most of its slot.  No class wastes more than the last
// one, and a page wastes less.
static_assert([] consteval {
    std::size_t most = kMostPageBytes - 1;
    std::size_t before = 0;
    for (std::uint8_t value = 1; value <= kSizeClassCount; ++value) {
        std::size_t const slot = slot_bytes(layout_check::class_at(value)).raw();
        most = core::max(most, slot - (before + 1));
        before = slot;
    }
    return most == kMostBlockWaste - 1;
}());
static_assert(shared_block_bytes(bytes_of(5000), core::ElementCount{std::size_t{2}}).raw()
              == 5000 + 2 * kMostBlockWaste);

}  // namespace foundation::alloc
