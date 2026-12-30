// Negative compile test.  This file must fail to compile.
//
// require_each_run of a set of runs takes what the stores of a frame give
// (foundation/core/ArenaFrame.h).  Op holds two runs, as after an edit that adds the
// second one, and the code stores only the first.  The second run would stay empty in
// silence.
//
// Expected diagnostic: no store filled the run at the index 1 of the two runs.

#include <foundation/core/ArenaFrame.h>

#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace fc = ::foundation::core;

struct[[= ::foundation::brand::arena_family_brand{}]] TestFamily final {};

using Arrays = fc::FrameRunSetSlot<std::uint16_t, TestFamily, fc::RunOf<std::uint32_t const, 0>,
                                   fc::RunOf<std::uint64_t const, 1>>;

struct Op {
    Arrays arrays{};
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<TestFamily> arena =
        fc::mint_bump_arena<TestFamily>(fc::ArenaBlockSize{fc::Quantity<fc::unit::Byte, std::size_t>{4096}});
    fc::with_arena_frame(arena, [alloc](auto& frame) noexcept -> void {
        auto const op = frame.template make<Op>(alloc);
        auto metas = frame.array(alloc, std::size_t{3}, std::uint32_t{7});
        auto const stored = frame.template store_runs<0, 0>(op, &Op::arrays, metas);
        Arrays::require_each_run(stored);
    });
    return 0;
}
