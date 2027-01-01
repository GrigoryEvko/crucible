// The compile-time checks of crucible/ExternalStorages.h.

#include <crucible/ExternalStorages.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

// The rows come first, and the context puts them on the line of the cursor of its reads.
static_assert(sizeof(ExternalStorages) == 48, "ExternalStorages: 16 rows + 16 links + 16 buckets = 48");
static_assert(std::is_same_v<std::underlying_type_t<ExternalStorages::Taken>, std::uint8_t>);
static_assert(!std::is_copy_constructible_v<ExternalStorages> && !std::is_move_constructible_v<ExternalStorages>);

// Four rows fill one cache line.
struct ExternalStoragesCheck {
    static_assert(sizeof(ExternalStorages::Row) == 16);
    static_assert(alignof(ExternalStorages::Row) == 8);
};

}  // namespace crucible
