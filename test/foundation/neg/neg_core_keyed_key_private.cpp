// A function reads the key of a holder.  The key is a private member of the
// holder, and no member gives it out, so no code outside the holder holds the
// key of a holder.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};
using Table = core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand>;

}  // namespace

int main() {
    Table table{};
    static_cast<void>(table.key_);
    return static_cast<int>(table.size());
}
