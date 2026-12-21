// The combine of scan_exclusive_grains keeps a Ref of an operand in a local of
// a helper that the frame body calls.  An operand can be a partial value of
// the scan of a grain, which ends in the door, so the kept Ref would name an
// object that no longer exists.  The store twin of the scan
// (StoringTreeCombine of foundation/core/Reduce.h) refuses the combine with
// its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Scan.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

template <class Out>
bool scan_and_keep(::foundation::core::View<int const> in, ::foundation::core::View<int const> carries,
                   Out out) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const keeping_combine = [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left + right;
    };
    namespace core = ::foundation::core;
    core::scan_exclusive_grains(core::mint_scan_grain_range<2>(
                                    in, core::GrainId{0}, core::side_as<core::side::Carries>(carries), std::move(out))
                                    .expect("the two grains of the input"),
                                0, keeping_combine);
    return kept.is_some();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<int, 4> const in{1, 2, 3, 4};
    core::FixedArray<int, 2> const carries{0, 3};
    auto outputs =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 0);
    bool is_kept = false;
    outputs = core::with_mut(std::move(outputs), [&](auto out) noexcept {
        is_kept =
            scan_and_keep(core::View<int const>{in.view()}, core::View<int const>{carries.view()}, std::move(out));
    });
    return is_kept ? 0 : 1;
}
