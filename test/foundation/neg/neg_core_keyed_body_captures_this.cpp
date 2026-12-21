// A body of the element door of a keyed holder captures this of the class that
// holds the holder as a member, and calls a member that gives the holder new
// storage.  The walk of the gate goes from this to the class, to its holder
// and to the key of the holder, so the gate of the key refuses the body.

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
    Holder() noexcept { reopen_(); }

    void write_after_replace() noexcept {
        table_.with_masked(0, [this](std::uint64_t& slot) noexcept {
            reopen_();
            slot = 3;
        });
    }

private:
    void reopen_() noexcept { table_.replace(mint_storage()); }

    core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand> table_{};
};

}  // namespace

int main() {
    Holder holder{};
    holder.write_after_replace();
    return 0;
}
