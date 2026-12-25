// Negative compile test.  This file must fail to compile.
//
// The value of a PublishSlot names the scope brand of an arena frame.  The body
// of with_mut publishes a local of its own in the slot of the caller, which then
// reads the local after it ended.  The brand of the value tells no life of the
// value, so the pointer of the slot is a borrow slot (the walk of
// foundation/core/CaptureStore.h).

#include <fixy/handle/PublishOnce.h>
#include <foundation/core/BumpArena.h>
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
        using Marked = Mark<typename Arena::brand_type>;
        ::fixy::handle::PublishSlot<Marked> slot{};
        fc::FixedList<int, 2> list{};
        static_cast<void>(fc::with_mut(std::move(list), [&slot](auto /*run*/) noexcept {
            Marked local{};
            auto& target = slot;
            target.publish(fc::to(local));
        }));
        return slot.observe()->value;
    });
}
