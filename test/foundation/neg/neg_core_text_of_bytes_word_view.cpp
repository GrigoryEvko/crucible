// mint_text_of_bytes takes the bytes of a View, one character for each byte.
// A View of wider elements is no run of characters, so the mint does not take
// it, and a reader of 16-bit words gets no text of half words.

#include <foundation/core/Region.h>

#include <cstdint>

int main() {
    auto const text = ::foundation::core::mint_text_of_bytes(::foundation::core::View<std::uint16_t const>{});
    return static_cast<int>(text.characters().size());
}
