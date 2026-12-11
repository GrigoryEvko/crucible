// A label under a Versioned declares no wire number, so a rename of the label
// changes its word between two versions, and the gate refuses it (rule 2 of
// the section on versions of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_versioned_label_without_number_types {
struct Grow {};
struct Shrink {};
}  // namespace neg_sess_versioned_label_without_number_types

using namespace neg_sess_versioned_label_without_number_types;

using Proto =
    s::Versioned<s::Versions{.oldest = 1, .current = 2},
                 s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Shrink, void>, s::End>>>;

int main() {
    s::ensure_versions_well_formed<Proto>();
    return 0;
}
