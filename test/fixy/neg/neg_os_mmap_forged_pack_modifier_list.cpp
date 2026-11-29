// The door of a region receives the modifier list of a pack.  The list comes
// from a function at namespace scope that is not a template.  This file
// tries to give each pack the empty list: it writes an explicit
// specialization of the function.  A function that is not a template has no
// specialization, so the language refuses it.  So no unit changes the list
// of a pack through this function.

#include <fixy/os/Mmap.h>

#include <meta>

template <>
consteval std::meta::info fixy::mmap::detail::region_modifiers_of_(std::meta::info /*pack*/) {
    return ^^fixy::mmap::detail::region_modifiers<>;
}

int main() { return 0; }
