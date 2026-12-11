// The oldest version is after the current one, so the gate refuses the
// protocol (rule 1 of the section on versions of fixy/session/Fold.h).

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_versions_out_of_order_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
}  // namespace neg_sess_versions_out_of_order_types

using namespace neg_sess_versions_out_of_order_types;

using Proto = s::Versioned<s::Versions{.oldest = 3, .current = 1}, s::Send<s::Labelled<Grow, int>, s::End>>;

int main() {
    s::ensure_versions_well_formed<Proto>();
    return 0;
}
