// One label of the choice declares a wire number and the other does not.
// A rename of the label with no number would change its word in silence, so
// the gate refuses the choice (rule 8 of the section on branches and labels
// of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_label_numbers_mixed_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct Shrink {};
}  // namespace neg_sess_label_numbers_mixed_types

using namespace neg_sess_label_numbers_mixed_types;

using Menu = s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>>;

int main() {
    s::ensure_choices_well_formed<Menu>();
    return 0;
}
