// Negative compile test.  This file must fail to compile.
//
// A Rec stands inside a Rec of the same name.  The inner binder would hide
// the outer one, so a Var of that name could not reach the outer loop.
//
// Expected diagnostic: [Rec_Name_Shadowed].
#include <fixy/session/Protocol.h>

namespace s = fixy::session;

namespace neg_sess_rec_name_shadowed_types {
struct Outer {};
}  // namespace neg_sess_rec_name_shadowed_types

using namespace neg_sess_rec_name_shadowed_types;

int main() {
    s::ensure_recursion_well_formed<s::Rec<Outer, s::Send<int, s::Rec<Outer, s::Recv<int, s::Var<Outer>>>>>>();
    return 0;
}
