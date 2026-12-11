// Negative compile test.  This file must fail to compile.
//
// No step or choice lies between the Var and its Rec, and an inner Rec is no
// guard.  The unfold of such a loop never reaches a step, so the protocol is
// not well-formed.
//
// Expected diagnostic: [Var_Not_Guarded].
#include <fixy/session/Protocol.h>

namespace s = fixy::session;

namespace neg_sess_var_not_guarded_types {
struct Outer {};
struct Inner {};
}  // namespace neg_sess_var_not_guarded_types

using namespace neg_sess_var_not_guarded_types;

int main() {
    s::ensure_recursion_well_formed<s::Rec<Outer, s::Rec<Inner, s::Var<Outer>>>>();
    return 0;
}
