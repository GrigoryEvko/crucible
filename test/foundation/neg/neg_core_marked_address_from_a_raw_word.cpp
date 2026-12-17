// Negative-compile test. This file must fail to compile.
//
// A raw word can hold a set bit below the alignment of its address, so a
// marked address comes only from its mint, which tests those bits.  No
// constructor takes a raw word.

#include <foundation/core/MarkedAddress.h>

#include <cstdint>

namespace {

struct HeadTag final {};

enum class Erased : std::uint8_t {
    none,
    erased,
};

}  // namespace

int main() {
    ::foundation::core::MarkedAddress<HeadTag, Erased> const head{std::uint64_t{0x1001}};
    return static_cast<int>(head.word() & 1U);
}
