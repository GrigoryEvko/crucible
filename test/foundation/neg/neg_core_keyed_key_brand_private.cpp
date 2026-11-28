// A function outside a holder names the type of the key of the holder, as a
// parameter that a root door could fill.  The brand of the key is a private
// member class of the holder, so no code outside the holder names the type of
// the key, and no root door and no mint gives a key of it.

#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};
using Table = core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand>;

[[nodiscard, maybe_unused]] std::uint64_t count_slots(Table const& table,
                                                      core::LoanKey<Table::key_brand>& key) noexcept {
    static_cast<void>(key);
    return table.size();
}

}  // namespace

int main() {
    Table const table{};
    return static_cast<int>(table.size());
}
