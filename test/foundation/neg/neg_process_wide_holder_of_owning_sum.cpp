// Negative-compile test. This file must fail to compile.
//
// CRUCIBLE_PROCESS_WIDE also marks an inline function that holds the object
// of the process as a static local and gives a reference to it.  The check of
// the marked objects reads the result of such a function as the object, and
// it refuses an owning sum that the object holds by value (the process-wide
// objects of foundation/core/Choice.h).
//
// Expected diagnostic: a marked function gives an object that holds an owning
// sum.

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>

namespace planted {

// A payload with a destructor, so an Option of it is an owning sum.
struct Held {
    int value = 0;
    ~Held() {}
};

// The object is const, and a borrow match of a const owning sum still counts
// its lend in the mutable count of the sum.
CRUCIBLE_PROCESS_WIDE [[nodiscard]] inline ::foundation::core::Option<Held> const& shared_held() noexcept {
    static constinit ::foundation::core::Option<Held> const held{};
    return held;
}

}  // namespace planted

static_assert(::foundation::core::detail::first_process_wide_owning_sum_(^^planted) == std::meta::info{},
              "a marked function gives an object that holds an owning sum by value");

int main() { return 0; }
