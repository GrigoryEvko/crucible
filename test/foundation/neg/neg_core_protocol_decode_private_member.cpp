// decode of the Protocol family calls no constructor of a class, so it
// refuses a class with a member that is not public, unless the class states
// decodes_each_image.  The flags below hold zero in their high bits by their
// one door, and decode of the byte 0xC0 would make flags that no door makes.

#include <foundation/core/Protocol.h>

#include <cstddef>
#include <cstdint>

class[[= ::foundation::core::derive_protocol{}]] LowFlags {
public:
    constexpr LowFlags() noexcept = default;

    [[nodiscard]] constexpr std::uint8_t bits() const noexcept { return bits_; }

private:
    std::uint8_t bits_ = 0;
};

int main() {
    ::foundation::core::FixedArray<std::byte, 1> const image{std::byte{0xC0}};
    return ::foundation::core::decode<LowFlags>(image.view()).is_ok() ? 0 : 1;
}
