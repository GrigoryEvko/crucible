// mint_foreign_c_text gives the one ForeignText of a C text of a foreign
// caller, or the refusal of a text past the bound, so a call that drops its
// result is refused.

#include <foundation/core/Region.h>

int main() {
    ::foundation::core::mint_foreign_c_text("path", ::foundation::core::ElementCount{8});
    return 0;
}
