// decode of the Protocol family calls no constructor of a class, so it
// refuses a class with a user-provided constructor, unless the class states
// decodes_each_image.  The constructor below keeps the count at most 8, and
// decode of the byte 0xFF would make a count that the constructor never makes.

#include <foundation/core/Protocol.h>

#include <cstddef>
#include <cstdint>

struct[[= ::foundation::core::derive_protocol{}]] SmallCount {
    std::uint8_t count = 0;

    constexpr SmallCount() noexcept = default;
    constexpr explicit SmallCount(std::uint8_t wanted) noexcept : count{wanted > 8 ? std::uint8_t{8} : wanted} {}
};

int main() {
    ::foundation::core::FixedArray<std::byte, 1> const image{std::byte{0xFF}};
    return ::foundation::core::decode<SmallCount>(image.view()).is_ok() ? 0 : 1;
}
