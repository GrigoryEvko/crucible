// The body of a scope gives a class that takes the type of its member from the body that a
// life of a call names.  The life holds no value itself, and the member of the class holds
// the loan, so the walk lists what the life names (gate of foundation/core/ScopeMint.h).

#include <foundation/Brand.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;
using ::foundation::brand::CallLife;

template <class Life>
struct Given;
template <class Name, class Value>
struct Given<CallLife<Name, Value>> final {
    Value held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        using Loan = core::Ref<int, typename Arena::brand_type>;
        return Given<CallLife<int, Loan>>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
