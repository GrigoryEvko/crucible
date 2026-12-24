// A frame door gives a loan of an outer call back, and an element of a branded
// view is no such loan.  parallel() gives the brand of the scope to a local array,
// which ends before the scope.  So a Ref of its element has the brand
// BrandedElement of the scope, which is no brand of a call, and the Ref does not
// leave the frame (FrameResult of foundation/core/Choice.h).

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/Keyed.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    return ::foundation::core::mint_branded_scope(values.view(), [](auto outer) noexcept -> int {
        ::foundation::core::FixedArray<int, 4> const local{41, 42, 43, 44};
        auto const beside = outer.parallel(local.view()).expect("the two counts are equal");
        auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
        auto const kept = holder.with_mut([beside](auto) noexcept {
            auto const [index, element] = *beside.enumerate().begin();
            return element;
        });
        return *kept == 41 ? 0 : 1;
    });
}
