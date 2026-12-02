// The counter of mint_partition_plan gives a raw count in place of an
// ElementCount.  A raw number carries no unit, so the mint takes only an
// ElementCount, or a Record of them, and the call does not compile.

#include <foundation/core/ArenaFrame.h>
#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace fc = ::foundation::core;

struct[[= ::foundation::brand::arena_family_brand{}]] ScratchFamily final {};

inline constexpr fc::ArenaBlockSize block{fc::Quantity<fc::unit::Byte, std::size_t>{4096}};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<ScratchFamily> scratch = fc::mint_bump_arena<ScratchFamily>(block);
    fc::FixedArray<std::uint32_t, 2> const counts{1u, 2u};
    // The body states its result type, so only the call of the mint is
    // refused, and no door of the body reads the refusal.
    bool const is_minted = fc::mint_branded_scope(counts.view(), [alloc, &scratch](auto scope) noexcept -> bool {
        auto const raw_count = [scope](auto index) noexcept { return std::size_t{scope.at(index)}; };
        return fc::mint_partition_plan<fc::PartShape<0>>(scope, raw_count, alloc, scratch).is_some();
    });
    return is_minted ? 0 : 1;
}
