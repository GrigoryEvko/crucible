// An Offer holds at most one Otherwise arm.  Two arms receive the same
// payload, so a word that no label names would enter either, and the gate
// names the rule that the choice breaks.

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_otherwise_twice_types {
struct[[= ::foundation::reflect::stable_number{1}]] Grow {};
}  // namespace neg_sess_otherwise_twice_types

using namespace neg_sess_otherwise_twice_types;

using Reader = s::Offer<s::Recv<s::Labelled<Grow, void>, s::End>, s::Otherwise<s::End>, s::Otherwise<s::End>>;

int main() {
    s::ensure_choices_well_formed<Reader>();
    return 0;
}
