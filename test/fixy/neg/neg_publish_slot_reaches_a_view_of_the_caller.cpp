// Negative compile test.  This file must fail to compile.
//
// A PublishSlot holds a pointer to a class of the caller, whose type names the
// scope brand of an arena frame.  The body of with_mut reads the pointer through
// a const reference to the slot, so it can store a View of its own array in the
// class.  The slot names the brand only through its value, so the store gate
// follows the pointer (the walk of foundation/core/CaptureStore.h).
//
// The body here stores nothing, because the gate reads the captures alone.  The
// fixture neg_publish_slot_view_of_a_local_behind_the_slot holds the store itself.

#include <fixy/handle/PublishOnce.h>
#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

namespace fc = ::foundation::core;
using Bytes = fc::Quantity<fc::unit::Byte, std::size_t>;

template <class Scope>
struct Keeper {
    using brand_type = Scope;
    fc::View<int const> note{};
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    return fc::with_bump_arena(alloc, Bytes{4096}, []<class Arena>(Arena& /*arena*/) noexcept -> int {
        using Kept = Keeper<typename Arena::brand_type>;
        Kept keeper{};
        ::fixy::handle::PublishSlot<Kept> slot{};
        slot.publish(fc::to(keeper));
        fc::FixedList<int, 2> list{};
        static_cast<void>(fc::with_mut(std::move(list), [&shared = std::as_const(slot)](auto /*run*/) noexcept {
            static_cast<void>(shared.observe());
        }));
        for (int const number : keeper.note)
            return number;
        return 0;
    });
}
