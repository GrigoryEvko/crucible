// ensure_bytes_fit compares a computed byte count with a budget.  Nine
// 8-byte fields are 72 bytes, and a cache line holds 64.

#include <foundation/core/Checked.h>

#include <cstdint>

consteval int nine_words_in_one_cache_line() {
    ::foundation::core::ensure_bytes_fit<
        64, ::foundation::core::safe_struct_bytes<std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t,
                                                  std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t,
                                                  std::uint64_t>>();
    return 0;
}

int main() { return nine_words_in_one_cache_line(); }
