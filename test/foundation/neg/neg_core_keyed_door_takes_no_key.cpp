// A function holds a key of the brand of a holder, as a root door gives one
// for a named brand, and calls a door of the holder with it.  No door of a
// holder takes a key: the holder opens its owner with its own key alone.  So a
// key from another source opens nothing.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>

#include <cstdint>
#include <utility>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};
using Table = core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand>;

[[maybe_unused]] void give_storage(Table& table, core::LoanKey<TableBrand>& key,
                                   core::MaskedArray<std::uint64_t>&& fresh) noexcept {
    table.replace(key, std::move(fresh));
}

}  // namespace

int main() {
    Table const table{};
    return static_cast<int>(table.size());
}
