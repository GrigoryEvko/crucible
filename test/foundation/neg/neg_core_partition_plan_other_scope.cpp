// The counter of mint_partition_plan takes an index of another branded scope.
// The plan keeps the counts of the indexes of its own scope, so a count of an
// index of another scope proves nothing of them, and the call does not
// compile.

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
    fc::FixedArray<std::uint32_t, 2> const others{2u, 1u};
    // The bodies state their result type, so only the call of the mint is
    // refused, and no door of a body reads the refusal.
    bool const is_minted =
        fc::mint_branded_scope(others.view(), [alloc, &scratch, &counts](auto other) noexcept -> bool {
            return fc::mint_branded_scope(counts.view(), [alloc, &scratch, other](auto scope) noexcept -> bool {
                using OtherIndex = decltype(*other.indices().begin());
                auto const count_of_other = [other](OtherIndex index) noexcept {
                    return fc::ElementCount{other.at(index)};
                };
                return fc::mint_partition_plan<fc::PartShape<0>>(scope, count_of_other, alloc, scratch).is_some();
            });
        });
    return is_minted ? 0 : 1;
}
