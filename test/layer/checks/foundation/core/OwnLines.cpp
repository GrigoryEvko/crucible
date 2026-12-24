// The compile-time checks of foundation/core/OwnLines.h.

#include <foundation/core/OwnLines.h>

#include <foundation/core/Atomic.h>
#include <foundation/core/Region.h>

#include <cstdint>

namespace foundation::core::own_lines_checks {

struct RunBrand final {};
struct Plain final {
    std::uint64_t word = 0;
    std::uint32_t half = 0;
    std::uint32_t rest = 0;
};
struct WithCell final {
    std::uint64_t word = 0;
    Atomic<std::uint64_t> cell{};
};

// A reader cannot write, so a const element is no element of the door.
static_assert(OwnableElement<std::uint32_t> && OwnableElement<Plain>);
static_assert(!OwnableElement<std::uint32_t const> && !OwnableElement<Plain const>);

// No atomic cell is an element, alone or in a class, because a second thread can write it.
static_assert(!OwnableElement<Atomic<std::uint64_t>> && !OwnableElement<WithCell>);

}  // namespace foundation::core::own_lines_checks
