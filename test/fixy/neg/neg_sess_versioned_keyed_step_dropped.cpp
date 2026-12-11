// The label of a keyed step outside a choice comes in version 2, and the
// protocol speaks version 1 too.  A version cannot drop a step from a
// sequence, so the gate refuses it (rule 4 of the section on versions of
// fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_versioned_keyed_step_dropped_types {
struct[[= ::foundation::reflect::stable_number{11}]][[= s::label_since{2}]] Pause {};
}  // namespace neg_sess_versioned_keyed_step_dropped_types

using namespace neg_sess_versioned_keyed_step_dropped_types;

using Proto = s::Versioned<s::Versions{.oldest = 1, .current = 2}, s::Send<s::Labelled<Pause, int>, s::End>>;

int main() {
    s::ensure_versions_well_formed<Proto>();
    return 0;
}
