// A copy of a run of Records with a pointer among their parts.  The rule of the
// byte doors reads each part of the element, so the pointer makes the Record a
// borrow.

#include <foundation/core/Record.h>
#include <foundation/core/Region.h>

using PointerAndCount = ::foundation::core::Record<int*, int>;

inline void copy_records(::foundation::core::View<PointerAndCount> target,
                         ::foundation::core::View<PointerAndCount const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
