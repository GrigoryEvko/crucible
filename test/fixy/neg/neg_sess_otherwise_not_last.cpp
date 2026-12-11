// The Otherwise arm is a branch that is no label, so it stands after each
// label branch of its Offer.  A label branch after it has a wire word that
// is not its position, and the gate names the rule that the choice breaks.

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_otherwise_not_last_types {
struct[[= ::foundation::reflect::stable_number{1}]] Grow {};
struct[[= ::foundation::reflect::stable_number{2}]] Shrink {};
}  // namespace neg_sess_otherwise_not_last_types

using namespace neg_sess_otherwise_not_last_types;

using Reader = s::Offer<s::Recv<s::Labelled<Grow, void>, s::End>, s::Otherwise<s::End>,
                        s::Recv<s::Labelled<Shrink, void>, s::End>>;

int main() {
    s::ensure_choices_well_formed<Reader>();
    return 0;
}
