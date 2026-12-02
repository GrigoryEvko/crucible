// A join proves at compile time that the bounds of its parts fit the
// capacity of the text.  Sixteen hexadecimal digits and a newline need 17
// characters, so a text of 16 refuses the join, also for a value whose digits
// would fit.

#include <foundation/core/TextJoin.h>

#include <cstdint>

int main() {
    ::foundation::core::FixedText<16> const line = ::foundation::core::join_text<16>(
        ::foundation::core::HexText<16>{std::uint64_t{1}}, ::foundation::core::TextLiteral{"\n"});
    return static_cast<int>(line.size());
}
