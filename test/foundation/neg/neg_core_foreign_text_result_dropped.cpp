// mint_foreign_text gives the one ForeignText of a foreign run, so a call
// that drops its result is refused.

#include <foundation/core/Region.h>

int main() {
    ::foundation::core::mint_foreign_text(static_cast<char const*>(nullptr), ::foundation::core::ElementCount{0});
    return 0;
}
