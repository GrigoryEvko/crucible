// The class below states the brand of an outer call, and its object is a local of an
// inner function.  to() gives its Ref a ScopedObjectBrand and not the brand of the call,
// because nothing proves the place of the object.  So the return of the Ref is a borrow
// of a local, and the borrow check refuses it, also beside a loan of the call that may
// leave the same function.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace fc = ::foundation::core;
using Bytes = fc::Quantity<fc::unit::Byte, std::size_t>;

namespace {

template <class Scope>
struct Marked final {
    using brand_type = Scope;
    int value = 0;
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return fc::with_bump_arena(alloc, Bytes{4096}, []<class Arena>(Arena&) noexcept -> int {
        auto give_local = []() noexcept {
            Marked<typename Arena::brand_type> local{7};
            return fc::to(local);
        };
        // No read of the value: the optimizer of Release would report it as one of a dead local.
        static_cast<void>(give_local());
        return 0;
    });
}
