// The form of the primitive with no key is the private member of
// PrimitiveDoor, and its one friend is the keyed raw_syscall.  A direct call
// of the member does not compile.

#include <foundation/os/Syscall.h>

namespace {

[[maybe_unused]] long read_through_the_door() noexcept {
    return ::foundation::os::detail::PrimitiveDoor::issue_(::foundation::os::Syscall::read, 0, 0, 0, 0, 0, 0);
}

}  // namespace
