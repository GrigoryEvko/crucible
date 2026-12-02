// mint_frame_partition names a shape that the plan does not hold for its run:
// the plan has one shape, and RunShapes names the shape at position 1.  The
// run would take parts of no shape of the plan, so the call does not compile.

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

struct[[= ::foundation::brand::arena_family_brand{}]] TestFamily final {};
struct[[= ::foundation::brand::arena_family_brand{}]] ScratchFamily final {};

inline constexpr fc::ArenaBlockSize block{fc::Quantity<fc::unit::Byte, std::size_t>{4096}};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena = fc::mint_bump_arena<TestFamily>(block);
    fc::BumpArena<ScratchFamily> scratch = fc::mint_bump_arena<ScratchFamily>(block);
    fc::FixedArray<std::uint32_t, 2> const counts{1u, 2u};
    // The bodies state their result type, so only the call of the mint is
    // refused, and no door of a body reads the refusal.
    bool const is_minted =
        fc::mint_branded_scope(counts.view(), [alloc, &arena, &scratch](auto scope) noexcept -> bool {
            auto const count_of = [scope](auto index) noexcept { return fc::ElementCount{scope.at(index)}; };
            auto plan = fc::mint_partition_plan<fc::PartShape<0>>(scope, count_of, alloc, scratch)
                            .expect("the plan of two indexes fits in a View");
            return fc::with_arena_frame(arena, [alloc, &plan](auto& frame) noexcept -> bool {
                auto items = frame.array(alloc, std::size_t{3}, std::uint32_t{0});
                return fc::mint_frame_partition<fc::RunShapes<1>>(plan, items).is_some();
            });
        });
    return is_minted ? 0 : 1;
}
