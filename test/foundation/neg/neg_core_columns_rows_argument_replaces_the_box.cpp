// The view form of with_rows reads the rows of a FixedColumns that a Box holds.  The
// body takes the Box as an argument that writes, and gives it a new object.  The
// assignment ends the old object with its columns, and the rows would then read
// freed storage.  A ColumnsView does not name its owner, so the door refuses each
// writer of a FixedColumns of the same types.

#include <foundation/core/Columns.h>
#include <foundation/core/Index.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct Holder {
    ::foundation::core::FixedColumns<4, std::uint64_t> columns{};
};

constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

}  // namespace

int main() {
    auto [is_filled, box] =
        ::foundation::core::with_mut(::foundation::core::mint_box<Holder>(kAlloc), [](Holder& holder) noexcept {
            return holder.columns.append(std::uint64_t{7}).is_ok();
        });
    static_cast<void>(is_filled);
    std::uint64_t const sum = ::foundation::core::with_rows(
        box->columns.view(),
        [](auto rows, ::foundation::core::Box<Holder>& owner) noexcept {
            owner = ::foundation::core::mint_box<Holder>(kAlloc);
            std::uint64_t total = 0;
            for (auto const row : rows.rows())
                total += rows.at(::foundation::core::index<0>(), row);
            return total;
        },
        box);
    return static_cast<int>(sum);
}
