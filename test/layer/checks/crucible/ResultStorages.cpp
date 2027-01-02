// The compile-time checks of crucible/ResultStorages.h.

#include <crucible/ResultStorages.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

static_assert(sizeof(ResultStorages) == 120,
              "ResultStorages: 16 entries + 16 ends + 16 generations + 16 addresses + 4 cursor + 4 newest + "
              "4 oldest place + 4 unnamed results + 32 list of the newest + 1 partial + 7 pad = 120");
static_assert(!std::is_copy_constructible_v<ResultStorages> && !std::is_move_constructible_v<ResultStorages>);

struct ResultStoragesCheck {
    // One cache line holds eight entries.
    static_assert(sizeof(ResultStorages::Entry) == 8 && alignof(ResultStorages::Entry) == 4);
    static_assert(std::is_same_v<std::underlying_type_t<ResultStorages::SlotUse>, std::uint8_t>);
};

}  // namespace crucible
