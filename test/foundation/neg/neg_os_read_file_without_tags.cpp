// A body reads a file of /proc with no tag.  The file door takes the tags IO
// and Block of foundation/core/IoTag.h, and only a context gives them.  So a
// call that names no tag finds no door, and a body with no context reads no
// file.

#include <foundation/core/Text.h>
#include <foundation/os/File.h>

int main() {
    ::foundation::core::FixedText<64> text{};
    auto const read = ::foundation::os::read_file("/proc/self/status", text);
    return static_cast<int>(read.is_ok());
}
