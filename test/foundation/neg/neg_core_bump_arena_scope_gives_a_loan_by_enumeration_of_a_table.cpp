// The body of a scope gives a class whose argument is an enumeration of a table of loans.
// Reflection goes from the enumeration to the table and to its argument, so the enumeration
// hides a type (hidden types of foundation/core/ScopeMint.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <meta>

namespace core = ::foundation::core;
using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

template <class Value>
struct Table final {
    enum class Mark : unsigned char {
        first
    };
};
template <class Mark>
struct Given final {
    typename[:std::meta::template_arguments_of(std::meta::parent_of(^^Mark))[0]:] held;
};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const kept = core::with_bump_arena(alloc, Bytes{4096}, [alloc]<class Arena>(Arena& arena) noexcept {
        using Loan = core::Ref<int, typename Arena::brand_type>;
        return Given<typename Table<Loan>::Mark>{arena.template make<int>(alloc, 7)};
    });
    return *kept.held;
}
