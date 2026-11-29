// The element door of a holder takes the index type that the class template
// keyed_owner_index_ gives for its owner.  This file states the index type int
// for a class of its own, in an explicit specialization of the template.  The
// rule specialization-home of the plugin refuses the specialization, because
// the template is at home in foundation/core/Keyed.h.  The language alone does
// not refuse it.

#include <foundation/core/Keyed.h>

namespace {
struct Stranger {};
}  // namespace

template <>
struct foundation::core::detail::keyed_owner_index_<Stranger> {
    using type = int;
};

int main() { return 0; }
