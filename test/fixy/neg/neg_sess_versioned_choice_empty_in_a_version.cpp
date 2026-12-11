// Version 3 drops each label of the choice, so the choice has no label to pick
// in that version, and the gate refuses it (rule 4 of the section on versions
// of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_versioned_choice_empty_in_a_version_types {
struct[[= ::foundation::reflect::stable_number{7}]][[= s::label_until{3}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]][[= s::label_until{3}]] Shrink {};
}  // namespace neg_sess_versioned_choice_empty_in_a_version_types

using namespace neg_sess_versioned_choice_empty_in_a_version_types;

using Proto =
    s::Versioned<s::Versions{.oldest = 1, .current = 3},
                 s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>>>;

int main() {
    s::ensure_versions_well_formed<Proto>();
    return 0;
}
