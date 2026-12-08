// mint_absolute_path_text gives the one absolute path of a PathText, or the
// error of a relative one, so a call that drops its result is refused.

#include <foundation/os/PathText.h>

int main() {
    ::foundation::os::mint_absolute_path_text(::foundation::os::PathText<8>{});
    return 0;
}
