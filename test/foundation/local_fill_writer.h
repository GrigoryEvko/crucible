#pragma once

// The writer of test_local_fill.cpp, in a unit of its own.  The test reads a
// local that this writer leaves alone, and the compiler must not see the body
// of the writer from the unit of the test.

#include <cstdint>

namespace local_fill_test {

// The key of a call: the writer writes only for an odd key.
enum class Parity : std::uint8_t {
    even,
    odd
};

// The value that the writer writes.
inline constexpr std::uint32_t kWritten = 7;

// Writes kWritten to word for an odd key, and leaves word alone for an even
// key.
void write_when_odd(std::uint32_t& word, Parity parity) noexcept;

}  // namespace local_fill_test
