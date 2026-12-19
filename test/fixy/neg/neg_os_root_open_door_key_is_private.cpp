// The root door of fixy/os/Fs.h makes the key of an open of a caller path
// (ProcessPathKey of foundation/os/ProcessPath.h), and its one friend is
// FileDoor, whose open of a root runs after the gate of
// open_root_directory.  A call of the key from outside is refused.

#include <fixy/os/Fs.h>

int main() {
    [[maybe_unused]] auto const key = foundation::os::RootOpenDoor::key_();
    return 0;
}
