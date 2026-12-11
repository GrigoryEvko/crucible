// Only an Offer holds an Otherwise arm.  The endpoint of a Select picks a
// branch and sends its word, and the arm has no word, so the gate names the
// rule that the choice breaks.

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_otherwise_in_a_select_types {
struct[[= ::foundation::reflect::stable_number{1}]] Grow {};
}  // namespace neg_sess_otherwise_in_a_select_types

using namespace neg_sess_otherwise_in_a_select_types;

using Writer = s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Otherwise<s::End>>;

int main() {
    s::ensure_choices_well_formed<Writer>();
    return 0;
}
