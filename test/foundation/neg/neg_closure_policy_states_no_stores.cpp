// Negative-compile test. This file must fail to compile.
//
// The policy of a door states what the door does about a body that can store a
// borrow of its own frame in an object of its caller.  The field stores of
// DoorPolicy has no preset answer (foundation/Closure.h), so a policy that does not
// state it does not compile, and a new door cannot forget the question.

#include <foundation/Closure.h>

namespace {

inline constexpr ::foundation::closure::DoorPolicy forgetful_policy{
    .crossing = ::foundation::closure::Crossing::ConcurrentThreads,
    .calls = ::foundation::closure::QttGrade::One,
};

}  // namespace

int main() { return forgetful_policy.asks_transfer_facts ? 0 : 1; }
