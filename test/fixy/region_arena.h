#pragma once

// The arena of the tests of OwnedRegion and of the fixtures of the region doors, of the
// shared read and of the parallel doors: a BumpArena of a family tag.  Each arena of the
// tests carries this one brand, so a helper can take each one.

#include <foundation/Brand.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

namespace test_owned_region {

struct[[= ::foundation::brand::arena_family_brand{}]] RegionFamily final {};
using Arena = ::foundation::core::BumpArena<RegionFamily>;

// An arena whose first block holds 64 KiB, enough for each run of the tests.
[[nodiscard]] inline Arena region_arena() noexcept {
    return ::foundation::core::mint_bump_arena<RegionFamily>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{std::size_t{1} << 16});
}

}  // namespace test_owned_region
