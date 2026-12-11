// The protocol speaks versions 2 and 3, so version 1 has no protocol, and a
// peer of version 1 gets no handle.  The constraint on the version refuses
// it with one reason.

#include <fixy/session/Projection.h>

namespace s = fixy::session;

namespace neg_sess_at_version_outside_versions_types {
struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
}  // namespace neg_sess_at_version_outside_versions_types

using namespace neg_sess_at_version_outside_versions_types;

using Proto = s::Versioned<s::Versions{.oldest = 2, .current = 3}, s::Send<s::Labelled<Grow, int>, s::End>>;

int main() { return static_cast<int>(sizeof(s::at_version_t<Proto, 1>)); }
