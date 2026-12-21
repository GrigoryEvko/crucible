// A body of the element door of a keyed holder captures its holder and opens a
// second frame of it.  The outer door lends one slot, and the inner door would
// lend the same slot.  A holder holds its key, so the gate of the key refuses a
// body that reaches the holder.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};

class Holder {
public:
    Holder() noexcept {
        table_.replace(core::mint_masked_array<std::uint64_t>(::foundation::effects::testing::test().alloc,
                                                              core::MaskedCount::constant<8>()));
    }

    // Two frames of one owner at one time.
    [[nodiscard]] bool open_second_frame() noexcept {
        return table_.with_masked(0, [&table = table_](std::uint64_t& slot) noexcept {
            slot = 1;
            table.with_masked(0, [](std::uint64_t& again) noexcept { again = 2; });
            return slot == 2;
        });
    }

private:
    core::Keyed<core::MaskedArray<std::uint64_t>, TableBrand> table_{};
};

}  // namespace

int main() {
    Holder holder{};
    return holder.open_second_frame() ? 0 : 2;
}
