// A run with a count that only the run time knows takes no part of a word.

#include <foundation/core/ByteWord.h>

namespace core = ::foundation::core;

template <class Brand>
void store(core::ViewMut<std::byte, Brand> run, std::uint64_t word) noexcept {
    core::write_low_bytes<core::ByteOrder::little>(run, word);
}
using Brand = decltype([] {});
template void store<Brand>(core::ViewMut<std::byte, Brand> run, std::uint64_t word) noexcept;

int main() { return 0; }
