// The body of a scope gives a class whose argument is an enumerator of an enumeration of
// the body.  The type of the value leads to the arena, as the enumeration itself does
// (hidden types of foundation/core/ScopeMint.h).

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
template <auto Mark>
struct Given final {
    LoanOf<typename[:std::meta::template_arguments_of(std::meta::parent_of(^^decltype(Mark)))[0]:]> held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        enum class Mark : unsigned char {
            first
        };
        return Given<Mark::first>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
