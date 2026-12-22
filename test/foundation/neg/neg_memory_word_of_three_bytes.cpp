// Negative-compile test. This file must fail to compile.
//
// No integer has 3 bytes, so a word of 3 bytes has no type.
//
// Expected diagnostic: the concept WordWidth names the width.

#include <foundation/core/MemoryRuns.h>

#include <cstddef>

[[nodiscard]] inline auto read_three_bytes(std::byte const& at) noexcept { return ::foundation::os::load_word<3>(&at); }

int main() {}
