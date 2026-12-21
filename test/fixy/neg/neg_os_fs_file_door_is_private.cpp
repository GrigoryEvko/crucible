// A public static factory on a Handle would open a descriptor with no
// context and no gate: an unsanitized path, raw O_* flags, a socket of
// any triple.  The calls live in door classes whose members are private,
// and only the gated mints are friends.  A direct call to the file door
// is refused, also the open of a root at an absolute path, which only the
// mint of a root set reaches.

#include <fixy/os/Fs.h>
#include <foundation/os/PathText.h>

int main() {
    [[maybe_unused]] auto opened = fixy::fs::FileDoor::open_root_path_(foundation::os::AbsoluteCText{"/etc"});
    return 0;
}
