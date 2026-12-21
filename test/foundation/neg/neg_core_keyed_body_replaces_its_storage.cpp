// A body of the element door of a keyed holder captures its holder and gives
// it new storage.  The storage of the lent slot would end while the body holds
// a reference into it, and the body then writes the slot.  A holder holds its
// key, so the gate of the key refuses a body that reaches the holder.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};

[[nodiscard]] core::MaskedArray<std::uint64_t> mint_storage() noexcept {
    return core::mint_masked_array<std::uint64_t>(::foundation::effects::testing::test().alloc,
                                                  core::MaskedCount::constant<8>());
}

class Holder {
public:
    Holder() noexcept { table_.replace(mint_storage()); }

    void write_after_replace() noexcept {
        table_.with_masked(0, [&table = table_](std::uint64_t& slot) noexcept {
            table.replace(mint_storage());
            slot = 3;
        });
    }

private:
    core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand> table_{};
};

}  // namespace

int main() {
    Holder holder{};
    holder.write_after_replace();
    return 0;
}
