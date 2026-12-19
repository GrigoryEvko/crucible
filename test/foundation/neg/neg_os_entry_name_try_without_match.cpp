// EntryName::try_from gives an Option of a name (foundation/os/EntryName.h):
// a text of a caller is a name only after the check.  So the result of the
// check is no name until a match or a test reads it, and a caller cannot use
// a text that the check refused as a name.

#include <foundation/core/Text.h>
#include <foundation/os/EntryName.h>

int main() {
    foundation::os::EntryName const name = foundation::os::EntryName::try_from(foundation::core::CText{"file"});
    return static_cast<int>(name.size());
}
