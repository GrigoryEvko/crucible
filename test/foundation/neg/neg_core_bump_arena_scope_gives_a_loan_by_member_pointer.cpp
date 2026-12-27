// The body of a scope gives a class that takes the type of its member from the target of a
// member pointer.  The walk lists no part of a member pointer, so it reads the member
// (hidden types of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

struct Owner final {};
template <class Pointer>
struct Given;
template <class Value>
struct Given<Value Owner::*> final {
    Value held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        using Loan = core::Ref<int, typename Arena::brand_type>;
        return Given<Loan Owner::*>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
