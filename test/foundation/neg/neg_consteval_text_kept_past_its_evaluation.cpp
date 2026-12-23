// A ConstevalText owns storage of the evaluation that builds it, so no constant
// keeps one.  freeze_text gives the characters that a program can keep.

#include <foundation/reflect/ConstevalText.h>

int main() {
    [[maybe_unused]] static constexpr ::foundation::reflect::ConstevalText text{"kept"};
    return 0;
}
