// Negative compile test.  This file must fail to compile.
//
// The class of a local states the scope brand of an arena frame.  So to() gives
// a Ref of the local with the brand ScopedObjectBrand of that scope, which tells
// no place.  The body of with_mut stores the Ref in an Option of the caller, which
// then reads the local after it ended.  Only the brand of the call itself is a
// loan of its frame (the walk of foundation/core/CaptureStore.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

namespace fc = ::foundation::core;
using Bytes = fc::Quantity<fc::unit::Byte, std::size_t>;

template <class Scope>
struct Mark {
    using brand_type = Scope;
    int value = 7;
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return fc::with_bump_arena(alloc, Bytes{4096}, []<class Arena>(Arena& /*arena*/) noexcept -> int {
        using Local = Mark<typename Arena::brand_type>;
        using Loan = decltype(fc::to(std::declval<Local const&>()));
        fc::Option<Loan> kept{fc::none};
        fc::FixedList<int, 2> list{};
        static_cast<void>(fc::with_mut(std::move(list), [&kept](auto /*run*/) noexcept {
            Local const local{};
            auto& target = kept;
            target = fc::some(fc::to(local));
        }));
        return kept.match([](Loan const& mark) noexcept { return mark->value; }, []() noexcept { return 0; });
    });
}
