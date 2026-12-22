// A copy of a run of a class with padding after its last member.  The bytes of
// the tail have no name, so the copy would take along what they hold.

#include <foundation/core/Region.h>

#include <cstdint>

struct WithTail {
    std::uint32_t word = 0;
    std::uint8_t tag = 0;
};

inline void copy_tails(::foundation::core::View<WithTail> target, ::foundation::core::View<WithTail const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
