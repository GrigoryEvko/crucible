// Negative-compile test. This file must fail to compile.
//
// A word becomes a stamp only where the code names the clock: the
// constructor of a stamp is explicit, so a raw count, such as a size, does
// not pass as a time in silence.

#include <foundation/core/Stamp.h>

#include <cstdint>

namespace {

struct NanosecondTag final {};

using Nanoseconds = ::foundation::core::Stamp<NanosecondTag, std::uint64_t>;

[[nodiscard]] std::uint64_t word_of(Nanoseconds stamp) noexcept { return stamp.word(); }

}  // namespace

int main() {
    std::uint64_t const bytes = 4096;
    return static_cast<int>(word_of(bytes) & 1U);
}
