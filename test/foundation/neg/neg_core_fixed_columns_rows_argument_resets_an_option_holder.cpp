// A body of the rows of a FixedColumns takes, as an argument that writes, an
// Option that holds the Box of a class that holds columns of the same types
// and capacity, and resets the Option.  When the Option holds the columns of
// the scope, the reset ends them, and the rows read freed storage.  The gate
// judges by type, so with_rows refuses such an argument.

#include <foundation/core/Choice.h>
#include <foundation/core/Columns.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

struct Holder {
    ::foundation::core::FixedColumns<4, std::uint64_t> columns{};
};

}  // namespace

int main() {
    ::foundation::core::Option<::foundation::core::Box<Holder>> held =
        ::foundation::core::some(::foundation::core::mint_box<Holder>(::foundation::effects::testing::test().alloc));
    Holder const scoped{};
    std::size_t const count = ::foundation::core::with_rows(
        scoped.columns,
        [](auto rows, ::foundation::core::Option<::foundation::core::Box<Holder>>& owner) noexcept {
            owner = ::foundation::core::none;
            return rows.size();
        },
        held);
    return static_cast<int>(count);
}
