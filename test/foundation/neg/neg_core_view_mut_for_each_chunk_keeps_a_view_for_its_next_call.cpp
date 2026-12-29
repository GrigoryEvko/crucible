// The body of for_each_chunk is an rvalue that holds a View by value, and its call is
// not const.  The walk calls it for each part, so a call can store a View of its own
// local in the body, and the next call reads it.  The walk refuses it (RepeatGates of
// foundation/core/DoorGates.h).

#include <foundation/core/Region.h>

#include <utility>

namespace {

struct RunBrand final {};

[[maybe_unused]] void walk_with_a_view(::foundation::core::ViewMut<int, RunBrand> run) noexcept {
    auto rest = ::foundation::core::for_each_chunk<4>(
        std::move(run), [kept = ::foundation::core::View<int const>{}](auto part) mutable noexcept {
            static_cast<void>(part);
            kept = ::foundation::core::View<int const>{};
        });
    static_cast<void>(rest);
}

}  // namespace

int main() { return 0; }
