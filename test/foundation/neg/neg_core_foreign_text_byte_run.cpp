// mint_foreign_text takes a run of char from a pointer and a count.  A pointer
// of unsigned char names no such run, so the call does not compile, and
// mint_foreign_view gives the View of such a run.

#include <foundation/core/Region.h>

int main() {
    auto const text = ::foundation::core::mint_foreign_text(static_cast<unsigned char const*>(nullptr),
                                                            ::foundation::core::ElementCount{0});
    return static_cast<int>(text.characters().size());
}
