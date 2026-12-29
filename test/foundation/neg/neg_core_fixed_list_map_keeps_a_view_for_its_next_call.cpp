// The function of map_list owns a memory with a mutable View.  Its call is const, and it
// still can store a View of its own local in the memory, which the call for the next
// element reads.  map_list refuses it (RepeatGates of foundation/core/DoorGates.h).

#include <foundation/core/List.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
struct Memory {
    mutable ::foundation::core::View<int const> kept{};
};
}  // namespace

int main() {
    ::foundation::core::FixedList<int, 4> list{};
    static_cast<void>(list.append(1));
    auto const mapped = ::foundation::core::map_list(std::move(list), [memory = Memory{}](int value) noexcept {
        memory.kept = ::foundation::core::View<int const>{};
        return value;
    });
    return mapped.size() == 0 ? 1 : 0;
}
