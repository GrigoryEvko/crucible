// An object of a scope arena keeps a Ref of a local object of a shorter call.  The
// class of the local states the scope brand of the arena, but no arena built the
// local.  So to() does not give its Ref the brand of the arena, and the arena does
// not keep it (ScopedObjectBrand of foundation/core/Ref.h).

#include <foundation/core/BumpArena.h>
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
    return ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [&alloc]<class Arena>(Arena& arena) noexcept -> int {
        using Brand = typename Arena::brand_type;
        using Loan = ::foundation::core::Ref<Node<Brand>, Brand>;
        auto const keep_a_local = [&alloc, &arena]() noexcept -> ::foundation::core::Ref<Loan, Brand> {
            Node<Brand> local{41};
            return arena.template make<Loan>(alloc, ::foundation::core::to(local));
        };
        return (*keep_a_local())->number;
    });
}
