// Negative compile test.  This file must fail to compile.
//
// The sub-protocol loops forever and reaches no End, so the protocol after
// the call could never run.  The call refuses it.
//
// Expected diagnostic: [Do_Sub_Never_Returns].
#include <fixy/session/Do.h>

namespace s = fixy::session;

int main() {
    using Called = s::Do<s::Loop<s::Send<int, s::Continue>>, s::Recv<int, s::End>>;
    static_cast<void>(sizeof(Called*));
    return 0;
}
