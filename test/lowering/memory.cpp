// The lowering probe of the copy and the fill of the base, of a count that is
// not constant (foundation/core/Region.h).  GCC emits memcpy and memset of
// the C library for such a count on each target
// (test/lowering/check_lowering.py).

#include <foundation/core/Region.h>

#include <cstdint>

namespace lowering {

using Words = ::foundation::core::View<std::uint64_t>;
using SourceWords = ::foundation::core::View<std::uint64_t const>;
using Bytes = ::foundation::core::View<std::uint8_t>;

bool copy_words(Words target, SourceWords source) noexcept;
void fill_bytes(Bytes target, std::uint8_t value) noexcept;

}  // namespace lowering

bool lowering::copy_words(Words target, SourceWords source) noexcept {
    return ::foundation::core::copy(target, source).is_ok();
}

void lowering::fill_bytes(Bytes target, std::uint8_t value) noexcept { ::foundation::core::fill(target, value); }
