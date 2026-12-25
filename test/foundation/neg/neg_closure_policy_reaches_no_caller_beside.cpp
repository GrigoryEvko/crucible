// Negative-compile test. This file must fail to compile.
//
// The policy of a door on concurrent threads says that no body reaches an object
// of its caller.  Only a door that escapes refuses each borrow of its body, so the
// answer is false, and check_closure of foundation/Closure.h stops the build.

#include <foundation/Closure.h>

namespace {

struct CountsInto {
    int& count;
};

inline constexpr ::foundation::closure::DoorPolicy false_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::One,
    .stores = ::foundation::closure::BodyStores::ReachesNoCaller,
};

}  // namespace

int main() {
    constexpr bool is_admitted =
        ::foundation::closure::check_closure(^^CountsInto, false_policy, "run_concurrently").is_admitted();
    return is_admitted ? 0 : 1;
}
