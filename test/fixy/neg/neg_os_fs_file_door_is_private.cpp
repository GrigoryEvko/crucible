// A public static factory on a Handle would open a descriptor with no
// context and no gate: an unsanitized path, raw O_* flags, a socket of
// any triple.  The calls live in door classes whose members are private,
// and only the gated mints are friends.  A direct call to the file door
// is refused, also with a sanitized absolute path.

#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>

int main() {
    [[maybe_unused]] auto opened = fixy::fs::FileDoor::open_directory_(fixy::absolute_path("/etc"));
    return 0;
}
