// The body of a scope gives a class that takes the type of its member from a local class
// of names, which stands one level deeper in the argument.  An argument hides a type at
// each depth (hidden types of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

template <class Inner>
struct Wrap final {};
template <class Wrapped>
struct Given;
template <class Names>
struct Given<Wrap<Names>> final {
    typename Names::Loan held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        struct Names final {
            using Loan [[maybe_unused]] = core::Ref<int, typename Arena::brand_type>;
        };
        return Given<Wrap<Names>>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
