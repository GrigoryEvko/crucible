// The end of an epoch ends each byte that the epoch gave out during the
// body, so a class that holds a View of the epoch must not leave it as the
// result.

#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

struct Holder {
    ::foundation::core::View<std::uint32_t> elements{};
    std::uint32_t count = 0;
};

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

}  // namespace

int main() {
    Owner owner{};
    static_cast<void>(owner.scratch.with_epoch(
        [](::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>& epoch) noexcept {
            auto run = epoch.array<std::uint32_t>(::foundation::effects::testing::test().alloc, 4, 7u)
                           .expect("the budget of the tag holds the run");
            return Holder{.elements = run.view(), .count = 4};
        }));
    return 0;
}
