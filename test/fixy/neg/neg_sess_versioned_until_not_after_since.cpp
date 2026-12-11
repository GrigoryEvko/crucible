// A label declares a last version that is not after its first, so no version
// has it, and the gate refuses it (rule 3 of the section on versions of
// fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_versioned_until_not_after_since_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]][[= s::label_since{2}]][[= s::label_until{2}]] Never {};
}  // namespace neg_sess_versioned_until_not_after_since_types

using namespace neg_sess_versioned_until_not_after_since_types;

using Proto =
    s::Versioned<s::Versions{.oldest = 1, .current = 3},
                 s::Select<s::Send<s::Labelled<Grow, void>, s::End>, s::Send<s::Labelled<Never, void>, s::End>>>;

int main() {
    s::ensure_versions_well_formed<Proto>();
    return 0;
}
