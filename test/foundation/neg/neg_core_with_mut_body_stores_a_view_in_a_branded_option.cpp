// Negative compile test.  This file must fail to compile.
//
// A class of the caller names the scope brand of an arena frame and holds a
// View, and an Option of the base holds that class.  The body of with_mut stores
// a View of its own array through the Option, and the caller reads the array
// after it ended.  The Option names the brand only through the class that it
// holds, so the store gate reads that class (the walk of
// foundation/core/CaptureStore.h).

#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

namespace fc = ::foundation::core;
using Bytes = fc::Quantity<fc::unit::Byte, std::size_t>;

template <class Scope>
struct Keeper {
    fc::View<int const> note{};
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return fc::with_bump_arena(alloc, Bytes{4096}, []<class Arena>(Arena& /*arena*/) noexcept -> int {
        using Kept = Keeper<typename Arena::brand_type>;
        fc::Option<Kept> kept{fc::none};
        fc::FixedList<int, 2> list{};
        static_cast<void>(fc::with_mut(std::move(list), [&kept](auto /*run*/) noexcept {
            fc::FixedArray<int, 4> const local{7, 7, 7, 7};
            auto& target = kept;
            Kept made{};
            made.note = local.view();
            target = fc::some(made);
        }));
        for (Kept const& held : kept) {
            for (int const number : held.note)
                return number;
        }
        return 0;
    });
}
