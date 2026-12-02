// mint_partition_plan takes a temporary scratch arena.  The plan reads its
// words in that arena, which ends at the end of the statement, so the call
// binds to the deleted twin and does not compile.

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
    fc::FixedArray<std::uint32_t, 2> const counts{1u, 2u};
    // The body states its result type, so only the call of the mint is
    // refused, and no door of the body reads the refusal.
    bool const is_minted = fc::mint_branded_scope(counts.view(), [alloc](auto scope) noexcept -> bool {
        auto const count_of = [scope](auto index) noexcept { return fc::ElementCount{scope.at(index)}; };
        return fc::mint_partition_plan<fc::PartShape<0>>(scope, count_of, alloc,
                                                         fc::mint_bump_arena<ScratchFamily>(block))
            .is_some();
    });
    return is_minted ? 0 : 1;
}
