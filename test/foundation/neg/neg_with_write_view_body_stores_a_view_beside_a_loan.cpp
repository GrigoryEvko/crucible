// Negative compile test.  This file must fail to compile.
//
// A class of the caller holds a loan of an arena frame and a View beside it, so
// its type names the scope brand of the frame.  The body of with_write_view
// stores a View of its own array there, and the caller reads the array after it
// ended.  The brand of the loan proves nothing about the View, so the store gate
// reads the members of the class (the walk of foundation/core/CaptureStore.h).

#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/PermissionFork.h>

#include <cstddef>
#include <utility>

namespace {

namespace fc = ::foundation::core;
namespace fp = ::foundation::permissions;
using Bytes = fc::Quantity<fc::unit::Byte, std::size_t>;

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};

template <class Loan>
struct Noted {
    Loan part;
    fc::View<int const> note{};
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return fc::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept -> int {
        using Loan = fc::Ref<int const, typename Arena::brand_type>;
        Noted<Loan> noted{.part = Loan{arena.template make<int>(alloc, 3)}};
        auto body = [&noted](auto const& /*view*/, auto const& /*ctx*/) noexcept {
            fc::FixedArray<int, 4> const local{7, 7, 7, 7};
            auto& target = noted;
            target.note = local.view();
        };
        ::foundation::linear::drop(fp::with_write_view(::foundation::effects::testing::foreground(),
                                                       fp::mint_permission_root<Region>(), std::move(body)));
        for (int const number : noted.note)
            return number;
        return 0;
    });
}
