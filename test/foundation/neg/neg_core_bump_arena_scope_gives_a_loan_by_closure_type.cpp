// The body of a scope gives a class that takes the type of its member from the result of a
// closure, which stands as a type argument.  A closure captures no loan here and names one
// in its result alone (hidden types of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

template <class Call>
struct Given final {
    decltype(Call{}()) held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        using Loan = core::Ref<int, typename Arena::brand_type>;
        return Given<decltype([] -> Loan { core::unreachable(); })>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
