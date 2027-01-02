#pragma once

// The question of a test about a whole run of bytes: does each byte hold one value?

#include <foundation/core/Algorithms.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test {

// True when each byte of the run holds the value: the first byte holds it, and each byte equals the one after it.  The
// compare of the base takes the bytes in vectors, and a sanitizer sees its reads as ranges.  A loop over the bytes of some
// MiB takes seconds there.  An empty run gives true.  Complexity: O(n).
[[nodiscard]] inline bool holds_only(::foundation::core::View<std::uint8_t const> bytes, std::uint8_t value) noexcept {
    if (bytes.size() == 0) return true;
    std::size_t const pairs = bytes.size() - 1;
    return *bytes.get(0).expect("the run has a byte") == value
        && ::foundation::core::equal(bytes.window(0, pairs).expect("the run has the first byte of each pair"),
                                     bytes.window(1, pairs).expect("the run has the second byte of each pair"));
}

}  // namespace crucible::test
