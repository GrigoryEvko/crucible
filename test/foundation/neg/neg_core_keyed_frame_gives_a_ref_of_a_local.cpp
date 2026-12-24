// A frame door gives a loan of an outer call back, and a local object of that call
// is no such loan.  The class of the local states the scope brand of the call, but
// the local ends before the scope.  So a Ref of it has the brand ScopedObjectBrand
// of the scope, which is no brand of a call, and the Ref does not leave the frame
// (FrameResult of foundation/core/Choice.h).

#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

template <class Brand>
struct Node final {
    using brand_type = Brand;
    int number = 0;
};
}  // namespace

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::core::with_bump_arena(alloc, Bytes{4096}, []<class Arena>(Arena&) noexcept -> int {
        Node<typename Arena::brand_type> local{4};
        auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
        auto const kept = holder.with_mut([&local](auto) noexcept { return ::foundation::core::to(local); });
        return kept->number == 4 ? 0 : 1;
    });
}
