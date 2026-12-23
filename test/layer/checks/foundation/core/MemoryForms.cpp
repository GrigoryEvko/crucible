// The compile-time checks of foundation/core/MemoryForms.h.

#include <foundation/core/MemoryForms.h>

namespace foundation::os::detail {

// The lean build checks nothing and takes the masked arms.
static_assert(memory_profile_of(MemoryBuild{})
              == MemoryProfile{.checks_overlap = false, .checks_shadow = false, .uses_masked_arms = true});

// Each build with the test oracles ends a memcpy of two ranges that
// overlap and a run past the end of its object.  A build of the full UBSan has
// the oracles and neither of the other sanitizers, and it keeps the masked
// arms.
static_assert(memory_profile_of(MemoryBuild{.has_test_oracles = true})
              == MemoryProfile{
                  .checks_overlap = true, .checks_shadow = false, .checks_object = true, .uses_masked_arms = true});

// AddressSanitizer and ThreadSanitizer see no masked access, so neither
// build takes a masked arm, and only AddressSanitizer has a shadow.
static_assert(memory_profile_of(MemoryBuild{.has_address_sanitizer = true, .has_test_oracles = true})
              == MemoryProfile{
                  .checks_overlap = true, .checks_shadow = true, .checks_object = true, .uses_masked_arms = false});
static_assert(memory_profile_of(MemoryBuild{.has_thread_sanitizer = true, .has_test_oracles = true})
              == MemoryProfile{
                  .checks_overlap = true, .checks_shadow = false, .checks_object = true, .uses_masked_arms = false});
static_assert(!memory_profile_of(MemoryBuild{.has_address_sanitizer = true}).uses_masked_arms);
static_assert(!memory_profile_of(MemoryBuild{.has_thread_sanitizer = true}).uses_masked_arms);

// The profile of this build follows its sanitizers and its oracles.
static_assert(kMemoryProfile == memory_profile_of(kMemoryBuild));
static_assert(kMemoryProfile.checks_overlap == ::foundation::has_test_oracles);
#if defined(__SANITIZE_ADDRESS__)
static_assert(kMemoryProfile.checks_shadow && !kMemoryProfile.uses_masked_arms);
#elif defined(__SANITIZE_THREAD__)
static_assert(!kMemoryProfile.checks_shadow && !kMemoryProfile.uses_masked_arms);
#else
static_assert(!kMemoryProfile.checks_shadow && kMemoryProfile.uses_masked_arms);
#endif

// True when the pieces of a copy of bytes cover each byte one time: each piece
// starts where the piece before it ends, and the last one ends at the end.  Each
// piece also starts at a multiple of its width, and none is wider than a chunk.
[[nodiscard]] consteval bool is_covered_once(std::size_t bytes) noexcept {
    std::size_t covered = 0;
    for (std::size_t place = 0; place < count_copy_pieces_(bytes); ++place) {
        CopyPiece const piece = copy_piece_at_(bytes, place);
        if (piece.offset != covered || piece.width == 0 || piece.width > kMemoryChunkBytes) return false;
        if (piece.offset % piece.width != 0) return false;
        covered += piece.width;
    }
    return covered == bytes;
}

// Two pieces that overlap give the same bytes, so no test of the bytes sees them.
// This check holds for each count that a copy of a constant count takes.
[[nodiscard]] consteval bool is_each_count_covered_once() noexcept {
    for (std::size_t bytes = 1; bytes <= 8 * kMemoryChunkBytes; ++bytes) {
        if (!is_covered_once(bytes)) return false;
    }
    return true;
}
static_assert(is_each_count_covered_once());

// The widest piece comes first: 16 and 8 bytes for 24, and 16, 8 and 4 for 28.
static_assert(count_copy_pieces_(24) == 2 && copy_piece_at_(24, 0).width == 16 && copy_piece_at_(24, 1).width == 8);
static_assert(count_copy_pieces_(28) == 3 && copy_piece_at_(28, 2).offset == 24 && copy_piece_at_(28, 2).width == 4);
static_assert(count_copy_pieces_(3 * kMemoryChunkBytes) == 3);

// The way of a copy of two ranges apart (way_of_copy_).  Each way gives the same
// bytes, so no test of the bytes sees a wrong one, and this table is the check of
// the rule.
inline constexpr std::size_t kBandForCheck = 8 * kMemoryChunkBytes;

// A copy of less than a page runs down below eight chunks in the page, also at
// the distance 0 and in each page, and up from there.
static_assert(way_of_copy_(0, 4095) == CopyWay::down && way_of_copy_(8192, 4095) == CopyWay::down);
static_assert(way_of_copy_(kBandForCheck - 1, 4095) == CopyWay::down);
static_assert(way_of_copy_(8192 + kBandForCheck - 1, 4095) == CopyWay::down);
static_assert(way_of_copy_(kBandForCheck, 4095) == CopyWay::up && way_of_copy_(4095, 4095) == CopyWay::up);

#if defined(__x86_64__)

// A copy of a page or more runs up at the distance 0 of each page.
static_assert(way_of_copy_(0, 4096) == CopyWay::up && way_of_copy_(8192, 4096) == CopyWay::up);
static_assert(way_of_copy_(0, 65536) == CopyWay::up);

// It loads ahead from 1 byte to eight chunks less 1 byte in each page, and at no
// other distance.
static_assert(way_of_copy_(1, 4096) == CopyWay::up_ahead && way_of_copy_(8192 + 1, 4096) == CopyWay::up_ahead);
static_assert(way_of_copy_(kBandForCheck - 1, 4096) == CopyWay::up_ahead);
static_assert(way_of_copy_(kBandForCheck, 4096) == CopyWay::up && way_of_copy_(4095, 4096) == CopyWay::up);

// A target below its source has a distance that wraps, and it runs up.
static_assert(way_of_copy_(~std::uintptr_t{0}, 4096) == CopyWay::up);

#else

// aarch64 has one rule for each size.
static_assert(way_of_copy_(0, 4096) == CopyWay::down && way_of_copy_(kBandForCheck, 4096) == CopyWay::up);

#endif

}  // namespace foundation::os::detail
