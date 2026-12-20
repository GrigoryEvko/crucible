// mint_foreign_c_text takes the first character of a C text as a pointer of
// char.  A pointer of unsigned char names a run of bytes, which holds no text
// that ends at a zero, so the call does not compile, and mint_foreign_view
// gives the View of such a run.

#include <foundation/core/Region.h>

int main() {
    auto const text = ::foundation::core::mint_foreign_c_text(static_cast<unsigned char const*>(nullptr),
                                                              ::foundation::core::ElementCount{8});
    return static_cast<int>(text.is_ok());
}
