// The body of the walk that writes the register runs of a frame is an rvalue that holds
// a View by value, and its call is not const.  The walk calls it for each run, so a call
// can store a View of its own local in the body, and the next call reads it.
// for_each_register_run refuses it (RegisterRunMutBody of foundation/Simd.h).

#include <foundation/Simd.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

namespace {

struct RunBrand final {};

[[maybe_unused]] void walk_with_a_view(::foundation::core::ViewMut<std::byte, RunBrand> run,
                                       ::foundation::core::View<std::byte const> source) noexcept {
    using Bytes = ::foundation::simd::vec<unsigned char, 16>;
    auto rests = ::foundation::simd::for_each_register_run<Bytes>(
        std::move(run), source,
        [kept = ::foundation::core::View<int const>{}](auto target, auto other) mutable noexcept {
            static_cast<void>(target);
            static_cast<void>(other);
            kept = ::foundation::core::View<int const>{};
        });
    static_cast<void>(rests);
}

}  // namespace

int main() { return 0; }
