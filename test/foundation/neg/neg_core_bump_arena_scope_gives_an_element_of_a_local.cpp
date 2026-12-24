// The scope of an arena gives a loan of an outer call back, and an element of a
// branded view is no such loan.  parallel() gives the brand of the outer scope to a
// local array, which ends before that scope.  So a Ref of its element has the brand
// BrandedElement of the scope, which is no brand of a call, and the Ref does not
// leave the scope of the arena (BumpScopeResult of foundation/core/BumpArena.h).

#include <foundation/core/Array.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;
}  // namespace

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    return ::foundation::core::mint_branded_scope(values.view(), [&alloc](auto outer) noexcept -> int {
        ::foundation::core::FixedArray<int, 4> const local{41, 42, 43, 44};
        auto const beside = outer.parallel(local.view()).expect("the two counts are equal");
        auto const kept = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [beside](auto&) noexcept {
            auto const [index, element] = *beside.enumerate().begin();
            return element;
        });
        return *kept == 41 ? 0 : 1;
    });
}
