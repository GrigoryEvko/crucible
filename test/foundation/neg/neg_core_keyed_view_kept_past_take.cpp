// A caller keeps the View of the read door of a keyed holder past the door,
// takes the array of the holder, ends it, and reads the View.  The read would
// be a read of freed memory.  The result of a body of the read door holds no
// borrow, so the door refuses a body that gives its View back, with no rule
// of the plugin.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

namespace core = ::foundation::core;

namespace {

struct TableBrand final {};

}  // namespace

int main() {
    core::Keyed<core::MaskedArray<int>, TableBrand> table{
        core::mint_masked_array<int>(::foundation::effects::testing::test().alloc, core::MaskedCount::constant<8>())};
    core::View<int const> const kept = table.with_view([](core::View<int const> run) noexcept { return run; });
    {
        core::MaskedArray<int> const given = table.take();
        static_cast<void>(given.size());
    }
    return *kept.get(3).expect("the View holds 8 elements");
}
