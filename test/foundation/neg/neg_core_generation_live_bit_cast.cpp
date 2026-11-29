// A live generation, built from the bytes of a word with the bit cast of the
// Scalar family.  Such a generation has no door that names its claim, and
// the word here is even, which no live generation is.  A generation holds a
// byte seal, and the walk of the Scalar family refuses a class with a seal.
// So the generation is not bit valid, and the bit cast has no candidate.

#include <foundation/core/Generation.h>
#include <foundation/core/Scalar.h>

#include <cstdint>

int main() {
    auto const forged =
        ::foundation::core::bit_cast<::foundation::core::LiveGeneration<std::uint32_t>>(std::uint32_t{2});
    return static_cast<int>(forged.raw());
}
