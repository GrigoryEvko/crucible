// A copy of a run of a class that moves and has no copy.  The class is trivially
// copyable for the compiler, because its move is trivial.  A copy of its bytes
// would make the second value that the class refuses.

#include <foundation/core/Region.h>

#include <cstdint>

class MovesAlone {
    std::uint32_t word_ = 0;

public:
    constexpr MovesAlone() noexcept = default;
    MovesAlone(MovesAlone const&) = delete;
    MovesAlone& operator=(MovesAlone const&) = delete;
    constexpr MovesAlone(MovesAlone&&) noexcept = default;
    constexpr MovesAlone& operator=(MovesAlone&&) noexcept = default;
};

inline void copy_movers(::foundation::core::View<MovesAlone> target,
                        ::foundation::core::View<MovesAlone const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
