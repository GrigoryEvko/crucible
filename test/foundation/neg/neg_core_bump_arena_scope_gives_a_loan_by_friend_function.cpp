// The body of a scope gives a class whose one argument is a plain class of a namespace.  A
// friend function of a class template gives that plain class the type of a loan, and the
// body defines the function.  So no argument leads to the loan, and the walk finds it in
// the member (hidden types of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <type_traits>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

struct Key final {
    friend constexpr auto give_type(Key);
};
template <class Type>
struct Gives final {
    friend constexpr auto give_type(Key) { return std::type_identity<Type>{}; }
};
template <class Named>
struct Given final {
    typename decltype(give_type(Named{}))::type held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        static_assert(sizeof(Gives<core::Ref<int, typename Arena::brand_type>>) != 0);
        return Given<Key>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
