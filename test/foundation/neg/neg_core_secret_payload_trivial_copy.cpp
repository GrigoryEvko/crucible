// Negative-compile test. This file must fail to compile.
//
// A class of a secret with a trivial copy lets each copy of its bytes leave a
// second secret that no holder clears.  The walk of HoldsSecret refuses the
// class, so no release door and no byte door gets an answer for it.  The end of
// a Box asks the walk.
//
// Expected diagnostic: the class carries secret_payload and has a trivial copy.

#include <foundation/core/Ref.h>
#include <foundation/core/Zeroize.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

struct[[= ::foundation::core::secret_payload{}]] Key {
    std::uint64_t word = 0;
};

int main() {
    ::foundation::core::Box<Key> const box =
        ::foundation::core::mint_box<Key>(::foundation::effects::testing::test().alloc, Key{.word = 7});
    return box->word == 7 ? 0 : 1;
}
