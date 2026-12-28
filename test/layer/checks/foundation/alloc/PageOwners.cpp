// The compile-time checks of foundation/alloc/PageOwners.h.

#include <foundation/alloc/PageOwners.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

namespace page_owners_check {

// A row whose T{} has a zero in each byte, a row with a padding byte, and a
// row whose T{} is not zero.
struct ZeroRow final {
    std::uint64_t count{};
    std::uint64_t weight{};
};
struct PaddedRow final {
    std::uint8_t tag{};
    std::uint64_t count{};
};
struct SevenRow final {
    std::uint64_t count = 7;
};
// T{} has zero bytes here, and no enumerator has the value zero.
enum class StartsAtOne : std::uint8_t {
    first = 1,
    second = 2
};

// An object with a destructor, which the release of the pages would not run.
struct EndsWithAReport final {
    std::uint64_t count = 0;
    ~EndsWithAReport() { count = 1; }
};

// Builds of a box: one that gives the type of the box, and one that gives
// another type.
struct BuildsZeroRow final {
    [[nodiscard]] ZeroRow operator()() const noexcept { return ZeroRow{}; }
};
struct BuildsCount final {
    [[nodiscard]] std::uint64_t operator()() const noexcept { return 7; }
};

}  // namespace page_owners_check

// An owner holds its pages alone: it moves, and it does not copy.
static_assert(std::is_nothrow_move_constructible_v<PageArray<page_owners_check::ZeroRow, 64>>);
static_assert(!std::is_copy_constructible_v<PageArray<page_owners_check::ZeroRow, 64>>);
static_assert(std::is_nothrow_move_constructible_v<PageBox<page_owners_check::ZeroRow>>);
static_assert(!std::is_copy_constructible_v<PageBox<page_owners_check::ZeroRow>>);

// The release of the pages ends each object with no destructor, so an object
// of an owner is trivially destructible, at most at the alignment of a page.
static_assert(PageObject<page_owners_check::ZeroRow> && !PageObject<page_owners_check::EndsWithAReport>);

// The zero mint starts each element over zero bytes, so it takes only a row
// whose T{} has a zero in each byte, and whose enumerations name zero.
static_assert(!CanMintZeroPageArray<page_owners_check::StartsAtOne, 64>);
static_assert(CanMintZeroPageArray<page_owners_check::ZeroRow, 64>);
static_assert(!CanMintZeroPageArray<page_owners_check::PaddedRow, 64>);
static_assert(!CanMintZeroPageArray<page_owners_check::SevenRow, 64>);

// The box mint builds the object that its build gives in place, so the
// build gives the type of the box.
static_assert(CanMintPageBox<page_owners_check::ZeroRow, page_owners_check::BuildsZeroRow>);
static_assert(CanMintPageBox<page_owners_check::ZeroRow, ValueInitBuild<page_owners_check::ZeroRow>>);
static_assert(!CanMintPageBox<std::uint64_t, page_owners_check::BuildsZeroRow>);
static_assert(!CanMintPageBox<page_owners_check::ZeroRow, page_owners_check::BuildsCount>);

}  // namespace foundation::alloc
