// The body of an epoch captures, by a reference that is not const, a class
// that holds only an unnamed bit-field.  The class is not empty, and
// reflection shows no base and no member of it, so the gate of the captures of
// with_epoch cannot tell what the body reaches through it.  The walk gives no
// answer for such a class: it stops the build and names the class.

#include <foundation/alloc/EpochArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

namespace unshown_capture {

struct Unshown {
    unsigned : 8;
};

}  // namespace unshown_capture

int main() {
    Owner owner{};
    unshown_capture::Unshown unshown{};
    return owner.scratch.with_epoch(
        [&unshown](::foundation::alloc::Epoch<::foundation::alloc::EpochOf<Owner::Scratch>>& epoch) noexcept {
            static_cast<void>(unshown);
            return *epoch.make<int>(::foundation::effects::testing::test().alloc, 5);
        });
}
