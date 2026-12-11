// Negative-compile test. This file must fail to compile.
//
// CRUCIBLE_PROCESS_WIDE marks an object that each thread of the process can
// reach.  A borrow match of an owning sum counts its lend with plain steps,
// so two threads that match a sum of such an object race on the count.  The
// check of the marked objects refuses an owning sum that a marked object holds
// by value (the process-wide objects of foundation/core/Choice.h).
//
// Expected diagnostic: a marked object holds an owning sum, and the
// diagnostic names the object.

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>

namespace planted {

// A payload with a destructor, so an Option of it is an owning sum.
struct Held {
    int value = 0;
    ~Held() {}
};

struct Registry {
    ::foundation::core::Option<Held> last{};
};

// The object is const, and a borrow match of a const owning sum still counts
// its lend in the mutable count of the sum.
CRUCIBLE_PROCESS_WIDE inline Registry const shared_registry{};

}  // namespace planted

static_assert(::foundation::core::detail::first_process_wide_owning_sum_(^^planted) == std::meta::info{},
              "a marked object holds an owning sum by value");

int main() { return 0; }
