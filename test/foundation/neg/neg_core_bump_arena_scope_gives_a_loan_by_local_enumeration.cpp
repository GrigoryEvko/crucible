// The body of a scope gives a class whose argument is an enumeration of the body.
// Reflection goes from the enumeration to the function that defines it, and from there to
// the arena, so the enumeration hides a type (hidden types of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <meta>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

template <class Arena>
using LoanOf = core::Ref<int, typename Arena::brand_type>;
template <class Mark>
struct Given final {
    LoanOf<typename[:std::meta::template_arguments_of(std::meta::parent_of(^^Mark))[0]:]> held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        enum class Mark : unsigned char {
            first
        };
        return Given<Mark>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
