// Negative compile test.  This file must fail to compile.
//
// A View has no brand of its own, but its element names the scope brand of an
// arena frame.  The body of with_mut could store a View of its own array of such
// elements in a View of the caller, which would then read the array after it
// ended.  The brand of an element tells no life of the run, so the View is a
// borrow slot (the walk of foundation/core/CaptureStore.h).  The gate reads only
// the types, so this body stores an empty View.

#include <foundation/core/BumpArena.h>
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
struct Mark {
    int value = 7;
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return fc::with_bump_arena(alloc, Bytes{4096}, []<class Arena>(Arena& /*arena*/) noexcept -> int {
        using Marked = Mark<typename Arena::brand_type>;
        fc::View<Marked const> kept{};
        fc::FixedList<int, 2> list{};
        static_cast<void>(
            fc::with_mut(std::move(list), [&kept](auto /*run*/) noexcept { kept = fc::View<Marked const>{}; }));
        for (Marked const& mark : kept)
            return mark.value;
        return 0;
    });
}
