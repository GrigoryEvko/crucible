// The combine of evaluate_tree_plan keeps a Ref of an operand in a local of a
// helper that the frame body calls.  An operand can be the value of a step in
// the scratch, which the frame door lends only until the body returns, so
// the kept Ref would outlive the frame.  The store twin of the door
// (StoringTreeCombine of foundation/core/Reduce.h) refuses the combine with
// its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

template <class Scratch>
bool evaluate_and_keep(::foundation::core::View<::foundation::core::TreeStep const> steps,
                       ::foundation::core::View<int const> leaves, Scratch scratch) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const keeping_combine = [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left + right;
    };
    bool const is_evaluated =
        ::foundation::core::evaluate_tree_plan(steps, leaves, std::move(scratch), keeping_combine).is_ok();
    return is_evaluated && kept.is_some();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    constexpr auto steps = core::plan_tree<4>();
    core::FixedArray<int, 4> const leaves{1, 2, 3, 4};
    auto scratch =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<3>(), 0);
    bool is_kept = false;
    scratch = core::with_mut(std::move(scratch), [&](auto out) noexcept {
        is_kept = evaluate_and_keep(core::View<core::TreeStep const>{steps.view()},
                                    core::View<int const>{leaves.view()}, std::move(out));
    });
    return is_kept ? 0 : 1;
}
