// A Versioned stands below a step, and the versions of a protocol stand at
// its root, so the gate refuses it (rule 1 of the section on versions of
// fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_versioned_not_at_root_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
}  // namespace neg_sess_versioned_not_at_root_types

using namespace neg_sess_versioned_not_at_root_types;

using Proto =
    s::Send<int, s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Send<s::Labelled<Grow, int>, s::End>>>;

int main() {
    s::ensure_versions_well_formed<Proto>();
    return 0;
}
