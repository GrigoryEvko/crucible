// The body of for_each_chunk_pair is an rvalue that holds a View by value, and its call
// is not const.  The walk calls it for each pair of parts, so a call can store a View of
// its own local in the body, and the next call reads it.  The walk refuses it
// (RepeatGates of foundation/core/DoorGates.h).

#include <foundation/core/Region.h>

#include <utility>

namespace {

struct RunBrand final {};

[[maybe_unused]] void walk_with_a_view(::foundation::core::ViewMut<int, RunBrand> run,
                                       ::foundation::core::View<int const> source) noexcept {
    auto rests = ::foundation::core::for_each_chunk_pair<4>(
        std::move(run), source, [kept = ::foundation::core::View<int const>{}](auto part, auto other) mutable noexcept {
            static_cast<void>(part);
            static_cast<void>(other);
            kept = ::foundation::core::View<int const>{};
        });
    static_cast<void>(rests);
}

}  // namespace

int main() { return 0; }
