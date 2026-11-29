// The body of the read frame of a Box holds a const reference to the object.
// A Hole of the Box would end that object and keep its storage, and a Box of a
// second type in the Hole would then put a float where the reference reads
// an int.  The body captures the Box by a reference that is not const, so the
// gate of the captures of the door refuses the call.

#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::Box<int> box = fc::mint_box<int>(alloc, 41);
    int const seen = fc::with_view(box, [&box](int const& object) noexcept {
        int const before = object;
        fc::Box<float> other = fc::mint_box<float>(fc::mint_hole(std::move(box)), 2.5f);
        static_cast<void>(other);
        return before;
    });
    return seen;
}
