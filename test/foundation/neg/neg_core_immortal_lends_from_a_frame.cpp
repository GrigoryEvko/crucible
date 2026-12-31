// An Immortal lends its object with the brand of static storage only to
// ref_of_static, which proves that the holder itself has static storage.  The holder
// below is a local of main, so such a Ref would dangle after the call.  The key of the
// door has only private constructors, so a caller cannot take the door by hand.

#include <foundation/core/Immortal.h>
#include <foundation/core/Ref.h>

int main() {
    foundation::core::Immortal<int> holder{};
    static_cast<void>(holder.fill(7));
    return *holder.lend_static({});
}
