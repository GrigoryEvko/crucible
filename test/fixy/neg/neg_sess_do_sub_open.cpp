// Negative compile test.  This file must fail to compile.
//
// The sub-protocol holds a Continue that it does not bind.  Inlined at the
// call, the Continue would bind a loop of the caller, so the call refuses it.
//
// Expected diagnostic: [Do_Sub_Open].
#include <fixy/session/Do.h>

namespace s = fixy::session;

int main() {
    using Called = s::Do<s::Send<int, s::Continue>, s::End>;
    static_cast<void>(sizeof(Called*));
    return 0;
}
