// A holder reads the count of the elements of its owner from the variable
// template keyed_owner_extent_v.  This file states a count of seven for a
// class of its own, in an explicit specialization of the variable.  The rule
// specialization-home of the plugin refuses the specialization, because the
// variable is at home in foundation/core/Keyed.h.  The language alone does
// not refuse it.

#include <foundation/core/Keyed.h>

#include <cstddef>

struct Stranger {};

template <>
inline constexpr std::size_t foundation::core::detail::keyed_owner_extent_v<Stranger> = 7;

int main() { return 0; }
