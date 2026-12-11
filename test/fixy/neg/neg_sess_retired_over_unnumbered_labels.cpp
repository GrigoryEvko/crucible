// The Retired stands above a choice whose labels declare no number, so the
// number that it retires names nothing, and the gate refuses it (rule 9 of
// the section on branches and labels of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_retired_over_unnumbered_labels_types {
struct Grow {};
struct Shrink {};
}  // namespace neg_sess_retired_over_unnumbered_labels_types

using namespace neg_sess_retired_over_unnumbered_labels_types;

using Menu =
    s::Retired<4, s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>>>;

int main() {
    s::ensure_choices_well_formed<Menu>();
    return 0;
}
