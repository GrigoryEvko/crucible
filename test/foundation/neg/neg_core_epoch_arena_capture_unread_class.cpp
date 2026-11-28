// The body of an epoch captures, by a reference that is not const, a class
// that holds only an unnamed bit-field.  The class is not empty, and
// reflection shows no base and no member of it, so the gate of the captures of
// with_epoch cannot tell what the body reaches through it.  The walk gives no
// answer for such a class: it stops the build and names the class.

#include <foundation/core/BumpArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {};
    ::foundation::core::EpochArena<Scratch> scratch = ::foundation::core::mint_epoch_arena<Scratch>(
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
        [&unshown](::foundation::core::Epoch<::foundation::core::EpochOf<Owner::Scratch>>& epoch) noexcept {
            static_cast<void>(unshown);
            return *epoch.make<int>(::foundation::effects::testing::test().alloc, 5);
        });
}
