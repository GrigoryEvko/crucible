// Negative compile test.  This file must fail to compile.
//
// A thread that pins two times gets two prior masks.  An assignment of the second one
// over the first one would lose the mask that the thread had at its start, and no
// restore could give it back.  So a prior mask has no assignment (PriorAffinity of
// fixy/os/Sched.h).

#include <fixy/os/Sched.h>

namespace {
void take_second_pin(::fixy::sched::PriorAffinity& first, ::fixy::sched::PriorAffinity second) noexcept {
    first = static_cast<::fixy::sched::PriorAffinity&&>(second);
}
}  // namespace

int main() {
    static_cast<void>(&take_second_pin);
    return 0;
}
