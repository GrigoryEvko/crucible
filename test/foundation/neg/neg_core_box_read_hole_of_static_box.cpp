// The body of the read frame of a Box holds a const reference to the object.
// The Box is a static local, so the body reaches it with no capture, and the
// gate of the captures of the door admits the body.  A Hole of the Box would
// end that object and keep its storage, and a Box of a second type in the Hole
// would then put a float where the reference reads an int.  The door carries
// the annotation borrow_match, so the rule borrow-match refuses the move of
// the Box in the body.  The static stands in a PROBE region, so the kind
// loan-key-static of the rule process-wide-state gives it no error.

#include <foundation/Quarantine.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

int main() {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[main](loan-key-static): the fixture reaches an owner through a static that its rule refuses")
    static fc::Box<int> box = fc::mint_box<int>(::foundation::effects::testing::test().alloc, 41);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    int const seen = fc::with_view(box, [](int const& object) noexcept {
        int const before = object;
        fc::Box<float> other = fc::mint_box<float>(fc::mint_hole(std::move(box)), 2.5f);
        static_cast<void>(other);
        return before;
    });
    return seen;
}
