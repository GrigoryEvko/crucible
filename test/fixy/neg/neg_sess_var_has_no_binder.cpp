// Negative compile test.  This file must fail to compile.
//
// A Var binds the nearest Rec of its name above it.  A Var with no such Rec
// names no loop, so the protocol is not well-formed, and the check of
// recursion names the node and the rule.
//
// Expected diagnostic: [Var_Has_No_Binder].
#include <fixy/session/Protocol.h>

namespace s = fixy::session;

namespace neg_sess_var_has_no_binder_types {
struct Outer {};
struct Inner {};
}  // namespace neg_sess_var_has_no_binder_types

using namespace neg_sess_var_has_no_binder_types;

int main() {
    s::ensure_recursion_well_formed<s::Rec<Inner, s::Send<int, s::Var<Outer>>>>();
    return 0;
}
