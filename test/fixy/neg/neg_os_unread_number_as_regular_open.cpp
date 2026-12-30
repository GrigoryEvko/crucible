// The door of an open with OPENAT2_REGULAR reads no type, because the kernel
// checked the type in that open (fixy/os/Fd.h).  This call names the number 3,
// which no such open gave, so it would get the type of a regular file with no
// check.  Only open_regular_beneath_ calls the door.

#include <fixy/Core.h>
#include <fixy/os/Fd.h>

#include <utility>

namespace fs = fixy::fs;

using Regular = fs::OpenedDescriptor<fs::OpenedType::regular_file>;

int main() {
    fixy::Result<int, foundation::os::Errno> const named{3};
    auto const own = [](Regular opened) noexcept { return std::move(opened).take(); };
    return fs::detail::OpenedDescriptorDoor::admit_regular_by_open(named, own).is_ok() ? 0 : 1;
}
