// The plan budget of a tag bounds the plans of its epochs, and the budget of
// the tag holds it, so a plan never takes the bytes of the runs of an epoch.
// The mint refuses a tag whose plan budget passes its budget.

#include <foundation/alloc/EpochArena.h>

#include <cstddef>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
        static consteval ::foundation::core::ByteCount epoch_plan_budget() noexcept {
            return ::foundation::core::ByteCount{8192};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() {
    Owner owner{};
    return static_cast<int>(owner.scratch.reserved_bytes() == 0);
}
