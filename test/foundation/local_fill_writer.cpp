// The writer of test_local_fill.cpp (local_fill_writer.h).

#include "local_fill_writer.h"

namespace local_fill_test {

[[gnu::noipa]] void write_when_odd(std::uint32_t& word, Parity parity) noexcept {
    if (parity == Parity::odd) {
        word = kWritten;
    }
}

}  // namespace local_fill_test
