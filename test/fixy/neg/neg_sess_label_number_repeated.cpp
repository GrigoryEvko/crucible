// Two labels of one choice declare one wire number, so the peer cannot tell
// the two labels apart, and the gate names the rule that the choice breaks
// (rule 8 of the section on branches and labels of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_label_number_repeated_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{7}]] Expand {};
}  // namespace neg_sess_label_number_repeated_types

using namespace neg_sess_label_number_repeated_types;

using Menu = s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Expand, void>, s::End>>;

int main() {
    s::ensure_choices_well_formed<Menu>();
    return 0;
}
