// Negative-compile test. This file must fail to compile.
//
// The body of an epoch captures a Lazy of a View by reference, and get_or_init
// keeps a View of a run of the epoch in it.  The Lazy holds the View in its own
// bytes, with no member of the type View, and it outlives the epoch, so a read
// of it after the epoch reads ended bytes.  A Lazy states that it owns an
// object of its type argument, so the store gate of with_epoch reads the View
// in it and refuses the body at compile time.

#include <fixy/Ctx.h>
#include <fixy/handle/Once.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

using Words = ::foundation::core::View<std::uint64_t const>;

int main() {
    constexpr ::fixy::TestRunnerCtx spin{::foundation::effects::testing::test()};
    Owner owner{};
    ::fixy::handle::Lazy<Words> kept{};
    owner.scratch.with_epoch(
        [&kept, &spin](::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>& epoch) noexcept {
            auto const run = epoch.array<std::uint64_t>(::foundation::effects::testing::test().alloc, 1, 5)
                                 .expect("the budget of the tag holds the run");
            static_cast<void>(kept.get_or_init(spin, [&run]() noexcept { return Words{run.view()}; }));
        });
    return static_cast<int>(kept.get_or_init(spin, []() noexcept { return Words{}; })->size());
}
