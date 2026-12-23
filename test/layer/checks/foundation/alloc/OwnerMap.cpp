// The compile-time checks of foundation/alloc/OwnerMap.h.

#include <foundation/alloc/OwnerMap.h>

#include <foundation/core/Atomic.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// The owner entry is 16 bits, zero bytes are no owner, and 0xFFFF is a span.
static_assert(sizeof(ChunkOwner) == 2);
static_assert(ChunkOwner{} == ChunkOwner::none);
static_assert(static_cast<std::uint16_t>(ChunkOwner::span) == 0xFFFF);

// The cell of an entry has the size and the alignment of the entry, so the
// map of entries of two bytes is an array of cells (the map read).
static_assert(sizeof(::foundation::core::Atomic<ChunkOwner>) == sizeof(ChunkOwner));
static_assert(alignof(::foundation::core::Atomic<ChunkOwner>) == alignof(ChunkOwner));

// The map is one word.  It copies as a word with a trivial copy constructor, and
// its seal keeps it from a byte image.
static_assert(sizeof(BiasedChunkMap) == 8 && BiasedChunkMap{}.is_empty());
static_assert(std::is_trivially_copy_constructible_v<BiasedChunkMap> && !std::is_trivially_copyable_v<BiasedChunkMap>);

// The tag byte: on aarch64 strip_tag removes bits 56 to 63, so a tagged
// address names the chunk of the same address with no tag.  On x86-64 it
// keeps each bit.  An address with no tag stays the same on each target.
namespace owner_map_check {

inline constexpr std::uint64_t kUntagged = (std::uint64_t{0x7F12} << 32) | (std::uint64_t{7} << kChunkShift) | 4096;
inline constexpr std::uint64_t kTagged = (std::uint64_t{0x5A} << 56) | kUntagged;

}  // namespace owner_map_check

static_assert(strip_tag(AddressWord{owner_map_check::kUntagged}) == AddressWord{owner_map_check::kUntagged});
#if defined(__aarch64__)
static_assert(strip_tag(AddressWord{owner_map_check::kTagged}) == AddressWord{owner_map_check::kUntagged});
static_assert(static_cast<std::uint64_t>(strip_tag(AddressWord{owner_map_check::kTagged})) >> kChunkShift
              == owner_map_check::kUntagged >> kChunkShift);
#else
static_assert(strip_tag(AddressWord{owner_map_check::kTagged}) == AddressWord{owner_map_check::kTagged});
#endif

}  // namespace foundation::alloc
