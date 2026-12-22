// A copy of a run of pointers to code.  A pointer to code is an address, and
// the copy of its bytes has no tie to the code that it names.

#include <foundation/core/Region.h>

inline void copy_calls(::foundation::core::View<void (*)() noexcept> target,
                       ::foundation::core::View<void (*const)() noexcept> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
