// An empty base that each code can build holds no state and no token, so the
// walk of decode skips it.  The base of this class is a key: only the class
// builds it, through a private constructor.  A decode of the class from bytes
// would build the key with no constructor, so decode refuses the class.

#include <foundation/core/Scalar.h>

#include <cstdint>

class KeyBase {
    constexpr KeyBase() noexcept = default;
    friend struct WordWithKey;
};
struct WordWithKey : KeyBase {
    std::uint32_t word = 0;
};

int main() { return foundation::core::decode<WordWithKey>(std::uint32_t{7}).is_some() ? 0 : 1; }
