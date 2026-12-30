// A memcpy over a OneOf behind a reference writes the same tag as a memcpy over the object
// itself, so the quarantine plugin refuses it too.

#include <foundation/core/OneOf.h>

#include <cstdint>

struct ForgedReading {
    std::uint32_t storage = 7;
    std::uint32_t tag_word = 200;
};

using Reading = ::foundation::core::OneOf<std::uint32_t, std::uint16_t>;

int main() {
    Reading forged{std::uint32_t{1}};
    Reading& target = forged;
    ForgedReading const bytes{};
    __builtin_memcpy(static_cast<void*>(&target), &bytes, sizeof(bytes));
    return forged.is<std::uint16_t>() ? 1 : 0;
}
