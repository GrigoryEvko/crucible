// Negative compile test.  This file must fail to compile.
//
// A body of for_each_grain_range captures nothing, and it could store a Ref of its own
// local in its part of a cut output.  The run and the slots hold floats.  The frame
// of each body ends before the caller reads the output, so the loop refuses an
// element that can keep a borrow (design note 6 of fixy/concurrent/Spawn.h).  The loop
// reads only the types, so this body stores no Ref.

#include <fixy/concurrent/Spawn.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

namespace {
// The runs of the caller.  The elements of the second one can keep a Ref.
struct SlotBrand final {};
struct ElementBrand final {};

[[maybe_unused]] void store_in_a_loop(rig::core::View<float const> run, rig::core::ViewMut<float, SlotBrand>&& slots,
                                      rig::core::ViewMut<rig::Element, ElementBrand>&& elements) noexcept {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    static_cast<void>(::fixy::spawn::for_each_grain_range<rig::core::GrainInputs::Run>(
        ctx, ::fixy::spawn::waiting_parts<2>(), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
        rig::core::GrainPlan<1>{::fixy::ElementCount{64}}, run, std::move(slots),
        ::fixy::spawn::cuts(std::move(elements)), [](auto range, auto part) noexcept {
            static_cast<void>(std::move(range).take_out());
            for (rig::Element& element : part) {
                element = rig::Element{rig::core::none};
            }
        }));
}
}  // namespace

int main() { return 0; }
