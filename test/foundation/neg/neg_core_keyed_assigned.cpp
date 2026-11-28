// A keyed holder takes the value of a second holder by a move assignment.  A
// holder takes no assignment: it gets new storage only through replace, which
// takes an owner and no holder.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <cstdint>
#include <utility>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};
using Table = core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand>;

}  // namespace

int main() {
    Table first{};
    Table second{};
    second = std::move(first);
    return static_cast<int>(second.size());
}
