// The owner form of with_rows reads the rows of a FixedColumns in place.  The
// rows of temporary columns would end with the full expression, so the door
// refuses a temporary FixedColumns.

#include <foundation/core/Columns.h>

#include <cstddef>
#include <cstdint>

int main() {
    std::size_t const count = ::foundation::core::with_rows(::foundation::core::FixedColumns<4, std::uint64_t>{},
                                                            [](auto rows) noexcept { return rows.size(); });
    return static_cast<int>(count);
}
