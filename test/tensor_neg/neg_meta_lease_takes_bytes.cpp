// A TensorMeta states no_start_over_bytes: only its constructors start its
// lifetime.  The write lease of a run of TensorMeta copies each element with
// the copy constructor of TensorMeta, from a TensorMeta.  A writer that gives
// the lease a run of bytes binds to the deleted overload, so the bytes never
// become a TensorMeta.

#include <crucible/TensorMeta.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::with_bump_arena(
        alloc, ::fixy::ArenaBlockSize{::fixy::Quantity<::fixy::unit::Byte, std::size_t>{4096}},
        [alloc](auto& arena) noexcept {
            static_cast<void>(arena.template write_array<crucible::TensorMeta>(
                alloc, ::fixy::ElementCount{1}, [](::fixy::ArenaWriteLease<crucible::TensorMeta>& lease) noexcept {
                    ::fixy::FixedArray<std::byte, sizeof(crucible::TensorMeta)> const bytes{};
                    lease.put_run(::fixy::View<std::byte const>{bytes.view()});
                }));
        });
    return 0;
}
