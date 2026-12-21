// The combine of evaluate_scan_plan keeps a Ref of an operand in a local of a
// helper that the frame bodies call.  An operand can be the value of a step in
// the scratch, which the frame door lends only until the body returns, so the
// kept Ref would outlive the frame.  The store twin of the door
// (StoringTreeCombine of foundation/core/Reduce.h) refuses the combine with its
// reason.  The plan of the fixture is empty, because the fixture only
// compiles.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Scan.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

template <class Scratch, class Out>
bool evaluate_and_keep(::foundation::core::View<int const> leaves, Scratch scratch, Out out) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const keeping_combine = [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left + right;
    };
    ::foundation::core::View<::foundation::core::TreeStep const> const steps{};
    ::foundation::core::View<::foundation::core::PlanNode const> const outputs{};
    bool const is_evaluated = ::foundation::core::evaluate_scan_plan(steps, outputs, leaves, std::move(scratch),
                                                                     std::move(out), 0, keeping_combine)
                                  .is_ok();
    return is_evaluated && kept.is_some();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<int, 4> const leaves{1, 2, 3, 4};
    auto scratch =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<3>(), 0);
    auto outputs =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 0);
    bool is_kept = false;
    scratch = core::with_mut(std::move(scratch), [&](auto step_out) noexcept {
        outputs = core::with_mut(std::move(outputs), [&](auto out) noexcept {
            is_kept = evaluate_and_keep(core::View<int const>{leaves.view()}, std::move(step_out), std::move(out));
        });
    });
    return is_kept ? 0 : 1;
}
