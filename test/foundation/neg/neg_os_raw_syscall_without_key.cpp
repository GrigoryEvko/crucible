// The primitive takes the key of its call, so a call with an enumerator and
// no key does not compile.

#include <foundation/os/Syscall.h>

namespace {

[[maybe_unused]] long read_with_no_key() noexcept {
    return ::foundation::os::raw_syscall(::foundation::os::Syscall::read, 0);
}

}  // namespace
