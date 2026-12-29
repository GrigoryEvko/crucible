// mint_text_of_bytes checks no count and no null pointer, because the View of
// its bytes proves both.  An address and a count prove nothing, so the mint has
// no such form, and mint_foreign_text checks those two parts.

#include <foundation/core/Region.h>

int main() {
    auto const text =
        ::foundation::core::mint_text_of_bytes(static_cast<char const*>(nullptr), ::foundation::core::ElementCount{0});
    return static_cast<int>(text.characters().size());
}
