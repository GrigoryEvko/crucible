// The run-time path of the size classes of foundation/alloc/Layout.h against
// the slots of the classes.
//
// For each size from 1 byte to 2 MiB, and for each alignment from 1 byte to
// 4 KiB, the class of class_for at run time is the smallest class whose slot
// holds the size and is a whole count of the alignment.  The reference walks
// the 64 slots in order.  The check file of the header holds the same facts
// at each bound of a class, at compile time.
//
// For each size from 1 byte to 4 MiB, the class of the bytes alone is the class
// of a formula with two arms, and each size past 2 MiB has no class.
//
// Bytes that are a whole count of the alignment have the class of the bytes
// alone, so a release needs no alignment.
//
// The slot of an offset of foundation/alloc/Metadata.h is right at each offset of
// one slab of each class (at each 16th one past 64 KiB under a sanitizer).  It names no slot for a word outside the slab: an
// address before the slab, a first byte of a slot with one other bit, and each
// word of a Philox sequence that a division refuses.
//
// The decode of each byte at run time gives a class for 1 to 64 only, and
// each key of 0 to 63 gives the class of its number plus one.

#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;

using ::fixy::TestRunnerCtx;
using ::foundation::core::ByteCount;

// The class of the number value, which the loops of the test keep in 1 to
// 64.
[[nodiscard]] alloc::SizeClass class_of(std::uint8_t value) noexcept {
    return alloc::SizeClass::check(value).expect("a class of the test lies in 1 to 64");
}

// The smallest class whose slot holds bytes and is a whole count of the
// alignment, from a walk of the slots, or 0 for none.  Complexity: O(64).
[[nodiscard]] std::uint8_t reference_class(std::size_t bytes, std::size_t alignment) noexcept {
    for (std::uint8_t value = 1; value <= alloc::kSizeClassCount; ++value) {
        std::size_t const slot = alloc::slot_bytes(class_of(value)).raw();
        if (slot < bytes) continue;
        if (slot % alignment != 0) continue;
        return value;
    }
    return 0;
}

// The class of class_for for a layout of bytes at the alignment, or 0 for
// none.  The bytes come from the loop of the caller, so the class comes from
// the run-time path.
[[nodiscard, gnu::noinline]] std::uint8_t run_time_class(std::size_t bytes, std::size_t alignment) noexcept {
    alloc::Layout const layout =
        alloc::mint_layout(ByteCount{bytes}, alloc::mint_alignment(ByteCount{alignment}).expect("a power of two"))
            .expect("the test gives a layout");
    for (alloc::SizeClass const size_class : alloc::class_for(layout)) {
        return size_class.number;
    }
    return 0;
}

// Each size to 2 MiB at the alignment of malloc.  Each slot is a whole count of that alignment, so a class
// has the sizes from the slot of the class before it to its own slot.  Complexity: O(2^21).
void test_each_size_has_its_class(TestRunnerCtx const& test) {
    std::size_t mismatches = 0;
    std::size_t bytes = 1;
    for (std::uint8_t value = 1; value <= alloc::kSizeClassCount; ++value) {
        std::size_t const slot = alloc::slot_bytes(class_of(value)).raw();
        CRUCIBLE_TEST_ASSERT(test, slot >= bytes && slot % 16 == 0);
        for (; bytes <= slot; ++bytes) {
            if (run_time_class(bytes, 16) != value) ++mismatches;
        }
    }
    CRUCIBLE_TEST_ASSERT(test, mismatches == 0 && bytes == alloc::kLargestSlotBytes + 1);
    CRUCIBLE_TEST_ASSERT(test, run_time_class(alloc::kLargestSlotBytes + 1, 16) == 0);
}

// The class of the bytes from a formula with two arms, or 0 past 2 MiB: steps of
// 16 bytes to 128 bytes, and above them the index of the highest bit of the
// last byte and the two bits after it.
[[nodiscard]] std::uint8_t two_arm_class(std::size_t bytes) noexcept {
    if (bytes > alloc::kLargestSlotBytes) return 0;
    if (bytes <= 128) return ::foundation::core::wrapping_narrow<std::uint8_t>((bytes + 15) / 16);
    std::size_t const last = bytes - 1;
    std::size_t top = 7;
    while ((last >> (top + 1)) != 0)
        ++top;
    return ::foundation::core::wrapping_narrow<std::uint8_t>((top - 5) * 4 + ((last >> (top - 2)) & 3) + 1);
}

// The class of class_of_rounded_bytes, or 0 for none.  The bytes come from the
// loop of the caller, so the class comes from the run-time path.
[[nodiscard, gnu::noinline]] std::uint8_t run_time_class_of_bytes(std::size_t bytes) noexcept {
    for (alloc::SizeClass const size_class : alloc::class_of_rounded_bytes(ByteCount{bytes})) {
        return size_class.number;
    }
    return 0;
}

// Each size to 4 MiB, half of them past the largest class.  Complexity:
// O(2^22 * 22).
void test_each_size_has_the_class_of_two_arms(TestRunnerCtx const& test) {
    std::size_t mismatches = 0;
    for (std::size_t bytes = 1; bytes <= 2 * alloc::kLargestSlotBytes; ++bytes) {
        if (run_time_class_of_bytes(bytes) != two_arm_class(bytes)) ++mismatches;
    }
    CRUCIBLE_TEST_ASSERT(test, mismatches == 0);
    CRUCIBLE_TEST_ASSERT(test, run_time_class_of_bytes(alloc::kLargestSlotBytes) == alloc::kSizeClassCount);
    CRUCIBLE_TEST_ASSERT(test, run_time_class_of_bytes(alloc::kLargestSlotBytes + 1) == 0);
    CRUCIBLE_TEST_ASSERT(test, run_time_class_of_bytes(~std::size_t{0}) == 0);
}

// The sizes around each bound of a class, at each alignment from 1 byte to
// 4 KiB.  Complexity: O(13 * 64 * 3 * 64).
void test_each_alignment_has_its_class(TestRunnerCtx const& test) {
    std::size_t mismatches = 0;
    for (std::size_t alignment = 1; alignment <= 4096; alignment *= 2) {
        for (std::uint8_t value = 1; value <= alloc::kSizeClassCount; ++value) {
            std::size_t const slot = alloc::slot_bytes(class_of(value)).raw();
            // The byte below the slot, the slot, and the byte above it.  Each
            // slot is at least 16 bytes, so the byte below is above zero.
            for (std::size_t step = 0; step < 3; ++step) {
                std::size_t const bytes = slot + step - 1;
                if (bytes > alloc::kLargestSlotBytes) continue;
                if (run_time_class(bytes, alignment) != reference_class(bytes, alignment)) ++mismatches;
            }
        }
    }
    CRUCIBLE_TEST_ASSERT(test, mismatches == 0);
}

// Bytes that are a whole count of the alignment have the class of the bytes
// alone, for each such count to 2 MiB at each alignment to 2 MiB.  So a
// release that gives the rounded bytes and no alignment names the class of
// the allocation.  An alignment of at most 16 bytes changes no class, so the
// loop starts above it.  Complexity: O(2^17).
void test_rounded_bytes_need_no_alignment(TestRunnerCtx const& test) {
    std::size_t mismatches = 0;
    std::size_t compared = 0;
    for (std::size_t alignment = 32; alignment <= alloc::kLargestSlotBytes; alignment *= 2) {
        for (std::size_t bytes = alignment; bytes <= alloc::kLargestSlotBytes; bytes += alignment) {
            if (run_time_class(bytes, alignment) != run_time_class(bytes, 1)) ++mismatches;
            ++compared;
        }
    }
    CRUCIBLE_TEST_ASSERT(test, compared == 2 * (alloc::kLargestSlotBytes / 32) - 1);
    CRUCIBLE_TEST_ASSERT(test, mismatches == 0);
}

// The value of a slot that names no slot.
constexpr std::size_t kNoSlot = ~std::size_t{0};

// The slot of slot_at, or kNoSlot for none.  The offset comes from the loop
// of the caller, so the slot comes from the run-time path.
[[nodiscard, gnu::noinline]] std::size_t run_time_slot(std::uint8_t value, std::size_t offset) noexcept {
    ::foundation::core::Option<alloc::SlabSlotIndex> const slot = alloc::slot_at(class_of(value), ByteCount{offset});
    if (slot.is_none()) return kNoSlot;
    return ::foundation::core::Option<alloc::SlabSlotIndex>{slot}
        .value_or(alloc::SlabSlotIndex{::foundation::core::StaticIndex<0>{}})
        .raw();
}

// The slot by a division, the oracle outside the inverse under test.
[[nodiscard]] std::size_t reference_slot(std::uint8_t value, std::size_t offset) noexcept {
    std::size_t const slot = alloc::slot_bytes(class_of(value)).raw();
    if (offset % slot != 0) return kNoSlot;
    if (offset / slot >= alloc::slab_slots(class_of(value))) return kNoSlot;
    return offset / slot;
}

// The walk of a slab takes each offset up to this one, and then each whole count of 16 bytes, the alignment of each
// slot.  Each offset of 32 chunks takes seconds under a sanitizer.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr std::size_t kEachOffset = alloc::kSlabUnitBytes;
#else
constexpr std::size_t kEachOffset = alloc::kSlabChunkBytes;
#endif

// The offsets of one slab of the class with a wrong slot.  The first byte of a slot
// has the index of the slot, and each other offset has none.  The walk knows the
// first bytes from their order, so it needs no division.  Complexity: O(slab).
[[nodiscard, gnu::noinline]] std::size_t count_wrong_slots(std::uint8_t value, std::size_t slab) noexcept {
    alloc::SizeClass const size_class = class_of(value);
    std::size_t const slot = alloc::slot_bytes(size_class).raw();
    std::size_t const slots = alloc::slab_slots(size_class);
    std::size_t wrong = 0;
    std::size_t offset = 0;
    for (std::size_t index = 0; index < slots; ++index) {
        std::size_t const end = index + 1 == slots ? slab : offset + slot;
        if (run_time_slot(value, offset) != index) ++wrong;
        for (++offset; offset < end; offset += offset < kEachOffset ? 1 : 16 - offset % 16) {
            if (alloc::slot_at(size_class, ByteCount{offset}).is_some()) ++wrong;
        }
        offset = end;
    }
    return wrong;
}

// The slot of an offset of foundation/alloc/Metadata.h, at each offset of one slab
// of each class.  Complexity: O(32 * 2^16 + 32 * 2^21).
void test_each_offset_has_its_slot(TestRunnerCtx const& test) {
    std::size_t mismatches = 0;
    for (std::uint8_t value = 1; value <= alloc::kSizeClassCount; ++value) {
        bool const is_small = value <= alloc::kLastSmallClass;
        mismatches += count_wrong_slots(value, is_small ? alloc::kSlabUnitBytes : alloc::kSlabChunkBytes);
    }
    CRUCIBLE_TEST_ASSERT(test, mismatches == 0);
    CRUCIBLE_TEST_ASSERT(test, run_time_slot(1, 0) == 0);
    CRUCIBLE_TEST_ASSERT(test, run_time_slot(1, alloc::kSlabUnitBytes - 16) == 4095);
    CRUCIBLE_TEST_ASSERT(test, run_time_slot(9, 160) == 1);
    CRUCIBLE_TEST_ASSERT(test, run_time_slot(9, 161) == kNoSlot);
    CRUCIBLE_TEST_ASSERT(test, run_time_slot(alloc::kSizeClassCount, 0) == 0);
    CRUCIBLE_TEST_ASSERT(test, run_time_slot(alloc::kSizeClassCount, alloc::kSlabChunkBytes) == kNoSlot);
}

// The words of the Philox sequence for each class, and its key.
constexpr std::size_t kDrawnWords = 4096;
constexpr std::uint64_t kOffsetKey = 0x534C4F54;

// The slot of a word that is no offset of a slab, for each class: the distance of
// an address before the slab, each first byte of a slot with one bit changed,
// which holds the tag bytes, and the words of a Philox sequence.  The division
// tells which of them is a first byte of a slot.  Complexity: O(slots * 66 +
// kDrawnWords) for each class.
void test_word_outside_a_slab_has_no_slot(TestRunnerCtx const& test) {
    std::size_t mismatches = 0;
    auto const compare = [&mismatches](std::uint8_t value, std::uint64_t offset) noexcept {
        if (run_time_slot(value, offset) != reference_slot(value, offset)) ++mismatches;
    };
    for (std::uint8_t value = 1; value <= alloc::kSizeClassCount; ++value) {
        std::uint64_t const slot = alloc::slot_bytes(class_of(value)).raw();
        std::uint64_t const slots = alloc::slab_slots(class_of(value));
        for (std::uint64_t index = 0; index < slots; ++index) {
            if (run_time_slot(value, 0 - (index + 1) * slot) != kNoSlot) ++mismatches;
            if (run_time_slot(value, (slots + index) * slot) != kNoSlot) ++mismatches;
            for (std::uint32_t bit = 0; bit < 64; ++bit) {
                compare(value, (index * slot) ^ (std::uint64_t{1} << bit));
            }
        }
        for (std::size_t drawn = 0; drawn < kDrawnWords; ++drawn) {
            ::foundation::core::Philox4x32::Counter const block =
                ::foundation::core::Philox4x32::generate(value * kDrawnWords + drawn, kOffsetKey);
            std::uint64_t const high = block.at(::foundation::core::index<0>());
            compare(value, (high << 32) | block.at(::foundation::core::index<1>()));
        }
    }
    CRUCIBLE_TEST_ASSERT(test, mismatches == 0);
}

// The decode of each byte that the loop gives at run time: a class for 1 to
// 64, with that number, and none for 0, 65 and each other byte.  The keys of
// 0 to 63 give the classes 1 to 64, and the key of 64 has no index.
[[nodiscard, gnu::noinline]] bool decodes_only_classes(std::uint32_t last) noexcept {
    bool is_right = true;
    for (std::uint32_t raw = 0; raw <= last; ++raw) {
        auto const byte = ::foundation::core::narrow<std::uint8_t>(raw).expect("the loop stays in a byte");
        ::foundation::core::Option<alloc::SizeClass> const decoded = alloc::SizeClass::check(byte);
        bool const is_class = raw >= 1 && raw <= alloc::kSizeClassCount;
        is_right = is_right && decoded.is_some() == is_class;
        for (alloc::SizeClass const size_class : decoded) {
            is_right = is_right && size_class.number == byte && size_class.value().raw() == byte;
        }
    }
    for (std::uint32_t raw = 0; raw <= alloc::kSizeClassCount; ++raw) {
        ::foundation::core::Option<alloc::SizeClassKey> const key = alloc::SizeClassKey::check(raw);
        is_right = is_right && key.is_some() == (raw < alloc::kSizeClassCount);
        for (alloc::SizeClassKey const held : key) {
            is_right = is_right && alloc::SizeClass::of_key(held).number == raw + 1;
        }
    }
    return is_right;
}

void test_each_byte_decodes_to_its_class(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, decodes_only_classes(255));
    CRUCIBLE_TEST_ASSERT(test, alloc::SizeClass::check(0).is_none() && alloc::SizeClass::check(65).is_none());
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_each_size_has_its_class(test);
    test_each_size_has_the_class_of_two_arms(test);
    test_each_alignment_has_its_class(test);
    test_rounded_bytes_need_no_alignment(test);
    test_each_offset_has_its_slot(test);
    test_word_outside_a_slab_has_no_slot(test);
    test_each_byte_decodes_to_its_class(test);
    return 0;
}
