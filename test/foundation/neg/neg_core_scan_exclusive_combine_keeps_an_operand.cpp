// The combine of scan_exclusive keeps a Ref of an operand in a local of a
// helper that the frame body calls.  An operand can be a partial value of the
// scan, which ends in the door, so the kept Ref would name an object that no
// longer exists.  The store twin of the scan (StoringTreeCombine of
// foundation/core/Reduce.h) refuses the combine with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Scan.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

template <class Out>
bool scan_and_keep(::foundation::core::View<int const> in, Out out) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const keeping_combine = [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left + right;
    };
    bool const is_scanned = ::foundation::core::scan_exclusive(in, std::move(out), 0, keeping_combine).is_ok();
    return is_scanned && kept.is_some();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<int, 4> const in{1, 2, 3, 4};
    auto sums =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 0);
    bool is_kept = false;
    sums = core::with_mut(std::move(sums), [&](auto out) noexcept {
        is_kept = scan_and_keep(core::View<int const>{in.view()}, std::move(out));
    });
    return is_kept ? 0 : 1;
}
