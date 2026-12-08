// mint_absolute_path_text takes a PathText, which holds no zero byte and fits
// its bound.  A TextView can hold a zero byte, so the mint refuses it.

#include <foundation/os/PathText.h>

int main() {
    auto const path = ::foundation::os::mint_absolute_path_text(::foundation::core::TextView{"/tmp"});
    return path.is_ok() ? 0 : 1;
}
