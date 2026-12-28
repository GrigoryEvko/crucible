// A body of the element door of a keyed holder captures a CallRef.  The
// CallRef hides a closure that reaches the object which holds the holder, so
// the call gives the holder new storage under the element that the door lends.
// The gate of the key reads no class behind the CallRef.  The store gate refuses the
// body, because a CallRef hides the captures of its callable.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};

struct Tables final {
    core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand> table{};
    std::uint64_t calls = 0;
};

[[nodiscard]] core::MaskedArray<std::uint64_t> mint_storage() noexcept {
    return core::mint_masked_array<std::uint64_t>(::foundation::effects::testing::test().alloc,
                                                  core::MaskedCount::constant<8>());
}

[[nodiscard]] std::uint64_t write_slot(Tables& tables) noexcept {
    auto reopen = [&tables]() noexcept { tables.table.replace(mint_storage()); };
    core::CallRef<void() noexcept> const hidden{reopen};
    return tables.table.with_masked(0, [&hidden](std::uint64_t& slot) noexcept {
        hidden();
        slot = 3;
        return slot;
    });
}

}  // namespace

int main() {
    Tables tables{};
    tables.table.replace(mint_storage());
    return static_cast<int>(write_slot(tables));
}
