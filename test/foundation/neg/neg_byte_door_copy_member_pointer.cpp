// A copy of a run of pointers to a data member.  The rule of the byte doors
// counts such a pointer as an address.

#include <foundation/core/Region.h>

namespace {
struct Holder {
    int field = 0;
};
}  // namespace

inline void copy_members(::foundation::core::View<int Holder::*> target,
                         ::foundation::core::View<int Holder::* const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
