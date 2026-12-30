// The door of a duplicate reads no type, because the Handle of the first number
// states the type of the one open file (fixy/os/Fd.h).  This call names the
// number 3, which no Handle holds, so it would get the type of a regular file
// with no check.  Only DuplicateDoor calls the door.

#include <fixy/Core.h>
#include <fixy/os/Fd.h>

#include <utility>

namespace fs = fixy::fs;

using Regular = fs::OpenedDescriptor<fs::OpenedType::regular_file>;

int main() {
    fixy::Result<int, foundation::os::Errno> const named{3};
    auto const own = [](Regular opened) noexcept { return std::move(opened).take(); };
    return fs::detail::OpenedDescriptorDoor::admit_duplicate<fs::OpenedType::regular_file>(named, own).is_ok() ? 0 : 1;
}
