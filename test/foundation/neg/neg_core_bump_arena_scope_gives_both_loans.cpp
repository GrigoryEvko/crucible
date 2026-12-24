// A loan of the arena of an outer scope leaves an inner scope, because the outer
// call is still open.  A loan of the arena of the inner scope does not leave it,
// also not in one Record with a loan of the outer one (BumpScopeResult of
// foundation/core/BumpArena.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;
}  // namespace

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [&alloc](auto& outer) noexcept -> int {
        auto const loan = outer.template make<int>(alloc, 1);
        auto const both = ::foundation::core::with_bump_arena(alloc, Bytes{4096}, [loan, &alloc](auto& inner) noexcept {
            return ::foundation::core::Record{loan, inner.template make<int>(alloc, 2)};
        });
        auto const [first, second] = both;
        return *first + *second;
    });
}
