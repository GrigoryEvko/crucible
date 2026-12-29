// The body of the walk of the register runs of two Views is an rvalue that holds a View
// by value, and its call is not const.  The walk calls it for each run, so a call can
// store a View of its own local in the body, and the next call reads it.
// for_each_register_run refuses it (RegisterRunBody of foundation/Simd.h).

#include <foundation/Simd.h>
#include <foundation/core/Region.h>

#include <cstddef>

namespace {

[[maybe_unused]] void walk_with_a_view(::foundation::core::View<std::byte const> run) noexcept {
    using Bytes = ::foundation::simd::vec<unsigned char, 16>;
    auto rests = ::foundation::simd::for_each_register_run<Bytes>(
        run, run, [kept = ::foundation::core::View<int const>{}](auto left, auto right) mutable noexcept {
            static_cast<void>(left);
            static_cast<void>(right);
            kept = ::foundation::core::View<int const>{};
        });
    static_cast<void>(rests);
}

}  // namespace

int main() { return 0; }
