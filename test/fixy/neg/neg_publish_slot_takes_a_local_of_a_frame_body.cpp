// Negative compile test.  This file must fail to compile.
//
// The value of a PublishSlot names the scope brand of an arena frame.  The body
// of with_mut captures the slot of the caller by a reference, so it can publish a
// local of its own there, and the caller then reads the local after its end.  The
// brand of the value tells no life of the value, so the pointer of the slot is a
// borrow slot (the walk of foundation/core/CaptureStore.h).
//
// The body here publishes nothing, because the gate reads the captures alone.  The
// fixture neg_handle_publish_slot_of_a_local holds the publish itself.

#include <fixy/handle/PublishOnce.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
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
        using Marked = Mark<typename Arena::brand_type>;
        ::fixy::handle::PublishSlot<Marked> slot{};
        fc::FixedList<int, 2> list{};
        static_cast<void>(
            fc::with_mut(std::move(list), [&slot](auto /*run*/) noexcept { static_cast<void>(slot.consume()); }));
        return slot.observe()->value;
    });
}
