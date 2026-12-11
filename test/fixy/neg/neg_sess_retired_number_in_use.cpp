// The Retired above the choice retires the number 7, and a label of the
// choice declares 7.  A peer of an older version reads 7 as the label that it
// named, so the gate refuses the protocol (rule 9 of the section on branches
// and labels of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_retired_number_in_use_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]] Shrink {};
}  // namespace neg_sess_retired_number_in_use_types

using namespace neg_sess_retired_number_in_use_types;

using Menu =
    s::Retired<7, s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>>>;

int main() {
    s::ensure_choices_well_formed<Menu>();
    return 0;
}
