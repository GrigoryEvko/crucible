// A keyed holder moves into a second holder.  A holder does not move, so a
// body of a door finds no second holder of its storage, and each holder keeps
// the one key that it minted in its place.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <cstdint>
#include <utility>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};
using Words = core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand>;

}  // namespace

int main() {
    Words first{};
    Words second{std::move(first)};
    return static_cast<int>(second.size());
}
