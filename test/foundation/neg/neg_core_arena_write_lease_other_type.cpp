// The write lease of a run of an arena takes only an element of its own type.
// A value of another type, also one that converts to the element, binds to the
// deleted overload of put, so each element starts in the copy constructor of
// the element from an element.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace fc = ::foundation::core;

struct Wide {
    std::uint64_t value = 0;

    constexpr Wide() noexcept = default;
    // A Wide converts from an integer, and the lease still refuses one.
    constexpr Wide(std::uint64_t raw) noexcept : value{raw} {}
};

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::with_bump_arena(alloc, fc::ArenaBlockSize{fc::Quantity<fc::unit::Byte, std::size_t>{4096}},
                        [alloc](auto& arena) noexcept {
                            static_cast<void>(arena.template write_array<Wide>(
                                alloc, fc::ElementCount{1},
                                [](fc::ArenaWriteLease<Wide>& lease) noexcept { lease.put(std::uint64_t{7}); }));
                        });
    return 0;
}
